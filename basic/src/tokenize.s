;---------------------------------------------------------------------------------------------
; Tokenizer: the line in lbuff becomes a tokenized line in the buffer at (lomem).
;
;   line:       number low, number high, line length, statements
;   statement:  offset of the next statement from the start of the line, statement token,
;               operands, then $14 (another statement follows) or $16 (end of line)
;
; Returns carry clear with the line in the buffer and its length in cox (zero means "delete
; this line number"), or carry set if there is nothing to store.
;
; The first statement name that the text starts with is the statement; text that starts with
; none of them is an assignment without LET. A statement's syntax routine is called with the
; stack pointer saved in spsave, and jumps to syn_fail from any depth when the text does not fit.
;---------------------------------------------------------------------------------------------
tokenize
        lda #<lbuff
        sta inbuff
        lda #>lbuff
        sta inbuff+1
        lda #0
        sta cix
        sta cox
        sta errpos
        sta dimmode
        tsx
        stx spsave
        jsr skipsp
        jsr is_digit
        bcs tk_direct
        jsr afp
        bcs tk_direct
        jsr fpi
        bcs tk_badnum
        lda fr0+1
        bmi tk_badnum           ;line numbers end at 32767
        sta linenum+1
        lda fr0
        sta linenum
        jmp tk_head
tk_badnum
        lda #0
        sta cix
tk_direct
        lda #<DIRECT_LINE
        sta linenum
        lda #>DIRECT_LINE
        sta linenum+1
tk_head lda linenum
        jsr emit
        lda linenum+1
        jsr emit
        jsr emit                ;line length, filled in at the end
        jsr skipsp
        sty cixline
        cmp #EOL
        bne tk_stmt
        lda #0                  ;a number alone deletes that line; an empty line does nothing
        sta cox
        lda linenum+1
        asl                     ;carry set for the direct line
        rts

; ---- the next statement
tk_stmt ldx spsave
        txs
        lda cox
        sta stmbeg
        jsr emit                ;offset of the next statement, filled in below
        jsr skipsp
        sty cixsave
        lda cox
        sta coxsave
        lda #0
        sta sidx
        lda #<statement_names
        sta nameptr
        lda #>statement_names
        sta nameptr+1

tk_try  ldx cixsave             ;does this statement's name start the text?
        ldy #0
tk_cmp  lda lbuff,x
        cmp #'.'
        beq tk_abbr             ;a period stands for the rest of the first name that fits
        lda (nameptr),y
        and #$7F
        cmp lbuff,x
        bne tk_nextname
        inx
        lda (nameptr),y
        bmi tk_named
        iny
        bne tk_cmp
tk_abbr inx
tk_named
        stx cix
        lda coxsave
        sta cox
        lda sidx
        jsr emit
        ldx sidx
        lda syntax_lo,x
        sta ptr1
        lda syntax_hi,x
        sta ptr1+1
        jsr tk_call
        jmp stmt_end
tk_call jmp (ptr1)

; The text does not fit the statement whose name it starts with: the line is an error. (A
; statement name is only ever tried once: POINTS=3 is POINT with bad operands, not an assignment.)
syn_fail
        lda cix
        sta errpos
        jmp syntax_error
tk_nextname
        ldx spsave
        txs
        lda #0
        sta dimmode
        ldy #0                  ;step to the next name
tk_skip lda (nameptr),y
        iny
        asl
        bcc tk_skip
        tya
        clc
        adc nameptr
        sta nameptr
        bcc tk_inc
        inc nameptr+1
tk_inc  inc sidx
        lda sidx
        cmp #NUM_STATEMENTS
        bcs tk_ilet
        jmp tk_try
tk_ilet lda cixsave             ;no statement name: an assignment without LET
        sta cix
        lda coxsave
        sta cox
        lda #TOK_ILET
        jsr emit
        jsr s_let
        ; fall into stmt_end

; ---- a statement's text was accepted: what follows it?
stmt_end
        jsr skipsp
        cmp #':'
        bne se_eol
        inc cix
        lda #TOK_EOS
        jsr emit
        jsr patch_stmt
        jmp tk_stmt
se_eol  cmp #EOL
        bne syn_fail
        lda #TOK_EOL
        jsr emit
        jsr patch_stmt
line_done
        ldy #2
        lda cox
        sta (lomem),y
        clc
        rts

; the statement that started at stmbeg ends here
patch_stmt
        ldy stmbeg
        lda cox
        sta (lomem),y
        rts

;---------------------------------------------------------------------------------------------
; Nothing fits. The line is kept as text under the ERROR token, and shown with the character
; where the furthest attempt stopped in inverse video.
;---------------------------------------------------------------------------------------------
syntax_error
        ldx spsave
        txs
        lda #3
        sta cox
        jsr emit                ;statement offset
        lda #TOK_ERROR
        jsr emit
        ldx cixline
se_copy lda lbuff,x
        jsr emit
        inx
        cmp #EOL
        bne se_copy
        lda cox
        ldy #3
        sta (lomem),y
        ; show it
        lda linenum+1
        bmi se_msg
        ldx linenum
        jsr print_u16
        lda #' '
        jsr put_char
se_msg  lda #<msg_error
        ldy #>msg_error
        jsr print_msg
        ldx cixline
se_show stx count
        lda lbuff,x
        cpx errpos
        bne se_put
        cmp #EOL
        beq se_put
        eor #$80
se_put  jsr put_char
        ldx count
        lda lbuff,x
        inx
        cmp #EOL
        bne se_show
        lda linenum+1
        bmi se_none             ;a direct line with an error is not kept
        jmp line_done
se_none sec
        rts

;---------------------------------------------------------------------------------------------
; Small pieces.
;---------------------------------------------------------------------------------------------

; Skip blanks. Returns the next character in A and its position in Y.
skipsp  ldy cix
ss_loop lda lbuff,y
        cmp #' '
        bne ss_done
        iny
        bne ss_loop
ss_done sty cix
        rts

; Append A to the tokenized line.
emit    sty tmp1
        ldy cox
        sta (lomem),y
        inc cox
        beq em_full
        ldy tmp1
        rts
em_full jmp error_line_too_long

; Carry clear if A is a digit / a capital letter.
is_digit
        cmp #'0'
        bcc is_no
        cmp #'9'+1
        rts
is_alpha
        cmp #'A'
        bcc is_no
        cmp #'Z'+1
        rts
is_no   sec
        rts

; The next character must be the one in A; it is consumed. X = token to emit (0 = none).
expect  sta tmp2
        jsr skipsp
        cmp tmp2
        bne ex_fail
        inc cix
        txa
        beq ex_ok
        jmp emit
ex_ok   rts
ex_fail jmp syn_fail

; Does the keyword at A (low) / Y (high) come next? Carry clear and consumed if so.
match_kw
        sta ptr2
        sty ptr2+1
        jsr skipsp
        tya
        tax
        ldy #0
mk_loop lda (ptr2),y
        and #$7F
        cmp lbuff,x
        bne mk_no
        inx
        lda (ptr2),y
        bmi mk_yes
        iny
        bne mk_loop
mk_yes  stx cix
        clc
        rts
mk_no   sec
        rts

kw_to   dta c'T',$CF
kw_step dta c'STE',$D0
kw_then dta c'THE',$CE
kw_not  dta c'NO',$D4
kw_or   dta c'O',$D2
kw_and  dta c'AN',$C4
kw_goto dta c'GOT',$CF
kw_gosub dta c'GOSU',$C2

;---------------------------------------------------------------------------------------------
; Constants.
;---------------------------------------------------------------------------------------------
numconst
        jsr afp
        bcs nc_fail
        lda #TOK_CNUM
        jsr emit
        ldx #0
nc_loop lda fr0,x
        jsr emit
        inx
        cpx #6
        bne nc_loop
        rts
nc_fail jmp syn_fail

; cix is at the opening quote. A string runs to the closing quote or the end of the line.
strconst
        lda #TOK_CSTR
        jsr emit
        lda cox
        sta tmp2                ;where the length goes
        jsr emit
        ldx #0
        ldy cix
sc_loop iny
        lda lbuff,y
        cmp #EOL
        beq sc_end
        cmp #'"'
        beq sc_quote
        jsr emit
        inx
        bne sc_loop
sc_quote
        iny
sc_end  sty cix
        ldy tmp2
        txa
        sta (lomem),y
        rts

;---------------------------------------------------------------------------------------------
; Variables. scan_var reads a name at cix: letters and digits, then $ for a string or ( for
; an array, both part of the name as stored. find_var looks it up, adding it if it is new,
; and emits its token ($80 + its number).
;---------------------------------------------------------------------------------------------
scan_var
        jsr skipsp
        jsr is_alpha
        bcs sv_fail
        sty nstart
sv_loop iny
        lda lbuff,y
        jsr is_alpha
        bcc sv_loop
        jsr is_digit
        bcc sv_loop
        ldx #$00
        cmp #'$'
        bne sv_arr
        ldx #$80
        bne sv_sfx
sv_arr  cmp #'('
        bne sv_end
        ldx #$40
sv_sfx  iny
sv_end  stx vtype
        sty cix
        tya
        sec
        sbc nstart
        sta nlen
        rts
sv_fail jmp syn_fail

find_var
        lda vntp
        sta ptr1
        lda vntp+1
        sta ptr1+1
        lda #0
        sta varnum
fv_entry
        ldy #0
        lda (ptr1),y
        beq fv_new              ;end of the table
        ldx nstart
fv_cmp  lda (ptr1),y
        bmi fv_last
        cmp lbuff,x
        bne fv_skip
        inx
        iny
        cpy nlen
        bcc fv_cmp
        bcs fv_skip             ;the table's name is longer
fv_last and #$7F
        cmp lbuff,x
        bne fv_skip
        iny
        cpy nlen
        beq fv_found
fv_skip ldy #0                  ;to the next name
fv_adv  lda (ptr1),y
        iny
        asl
        bcc fv_adv
        tya
        clc
        adc ptr1
        sta ptr1
        bcc fv_cnt
        inc ptr1+1
fv_cnt  inc varnum
        bpl fv_entry
        jmp error_too_many_vars
fv_new  lda varnum
        bmi fv_many
        lda nlen                ;the name, at the end of the name table
        ldx #vntd
        jsr expand
        ldy nlen
        dey
        tya
        clc
        adc nstart
        tax
        lda lbuff,x
        ora #$80
fv_name sta (vntd),y
        dex
        dey
        bmi fv_named
        lda lbuff,x
        bpl fv_name
fv_named
        clc
        lda vntd
        adc nlen
        sta vntd
        bcc fv_val
        inc vntd+1
fv_val  lda #8                  ;its value, at the end of the value table
        ldx #stmtab
        jsr expand
        ldy #7
        lda #0
fv_zero sta (stmtab),y
        dey
        bne fv_zero
        lda vtype
        sta (stmtab),y
        iny
        lda varnum
        sta (stmtab),y
        clc
        lda stmtab
        adc #8
        sta stmtab
        bcc fv_found
        inc stmtab+1
fv_found
        lda varnum
        ora #$80
        jmp emit
fv_many jmp error_too_many_vars
