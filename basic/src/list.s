;---------------------------------------------------------------------------------------------
; LIST: turn the tokenized program back into text.
;---------------------------------------------------------------------------------------------
x_list  lda stmtab
        sta lptr
        lda stmtab+1
        sta lptr+1
li_line ldy #1
        lda (lptr),y
        bmi li_done             ;the direct line is not listed
        jsr list_line
        ldy #2
        clc
        lda (lptr),y
        adc lptr
        sta lptr
        bcc li_line
        inc lptr+1
        bne li_line
li_done rts

; List the line at lptr.
list_line
        ldy #1
        lda (lptr),y
        pha
        dey
        lda (lptr),y
        tax
        pla
        jsr print_u16
        lda #' '
        jsr put_char
        ldy #3
ll_stmt lda (lptr),y            ;where this statement ends
        sta lend
        iny
        lda (lptr),y            ;its token
        iny
        sty exidx
        cmp #TOK_ERROR
        beq ll_err
        cmp #TOK_ILET
        beq ll_ops
        pha
        ldx #<statement_names
        ldy #>statement_names
        jsr print_nth
        lda #' '
        jsr put_char
        pla
        cmp #2                  ;REM and DATA are followed by their text
        bcs ll_ops
ll_text ldy exidx
        lda (lptr),y
        inc exidx
        pha
        jsr put_char
        pla
        cmp #EOL
        bne ll_text
        rts
ll_err  lda #<msg_error
        ldy #>msg_error
        jsr print_msg
        lda #' '
        jsr put_char
        jmp ll_text

ll_ops  ldy exidx
        cpy lend
        bcc ll_tok
        jmp ll_next
ll_tok
        lda (lptr),y
        inc exidx
        cmp #$80
        bcs ll_var
        cmp #TOK_CNUM
        beq ll_num
        cmp #TOK_CSTR
        bne ll_oper
        jmp ll_str
ll_oper
        cmp #TOK_EOL
        beq ll_ops
        cmp #FIRST_FUNCTION
        bcs ll_func
        sec
        sbc #TOK_COMMA
        ldx #<operator_names
        ldy #>operator_names
        jsr print_nth
        jmp ll_ops
ll_func sbc #FIRST_FUNCTION     ;(carry is set)
        ldx #<function_names
        ldy #>function_names
        jsr print_nth
        jmp ll_ops
ll_var  and #$7F
        ldx vntp
        ldy vntp+1
        jsr print_nth
        jmp ll_ops
ll_num  ldx #0
        ldy exidx
ln_copy lda (lptr),y
        sta fr0,x
        iny
        inx
        cpx #6
        bne ln_copy
        sty exidx
        jsr fasc
        ldy #0
ln_out  lda (inbuff),y
        pha
        and #$7F
        sty tmp2
        jsr put_char
        ldy tmp2
        iny
        pla
        bpl ln_out
        jmp ll_ops
ll_str  lda #'"'
        jsr put_char
        ldy exidx
        lda (lptr),y
        sta count
        inc exidx
ls_char lda count
        beq ls_end
        dec count
        ldy exidx
        lda (lptr),y
        inc exidx
        jsr put_char
        jmp ls_char
ls_end  lda #'"'
        jsr put_char
        jmp ll_ops

ll_next ldy #2                  ;was that the last statement of the line?
        lda (lptr),y
        cmp lend
        beq ll_eol
        ldy lend
        jmp ll_stmt
ll_eol  lda #EOL
        jmp put_char

; Print entry A of a table of names at X (low) / Y (high); each name ends with its top bit set.
print_nth
        stx ptr2
        sty ptr2+1
        tax
        ldy #0
pn_find cpx #0
        beq pn_out
pn_skip lda (ptr2),y
        iny
        bne pn_s1
        inc ptr2+1
pn_s1   asl
        bcc pn_skip
        dex
        jmp pn_find
pn_out  lda (ptr2),y
        pha
        and #$7F
        beq pn_none             ;an entry that prints nothing
        sty tmp2
        jsr put_char
        ldy tmp2
pn_none iny
        bne pn_o1
        inc ptr2+1
pn_o1   pla
        bpl pn_out
        rts
