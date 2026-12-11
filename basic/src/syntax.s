;---------------------------------------------------------------------------------------------
; Statement syntax. Each routine reads its statement's operands from lbuff at cix and emits
; their tokens. A routine returns when the text fits and jumps to syn_fail when it does not.
;---------------------------------------------------------------------------------------------

s_none  rts

; REM and DATA keep the rest of the line as it was typed, ending with the EOL character.
s_rem   jsr skipsp              ;blanks before the text are not kept
        ldx cix
sr_copy lda lbuff,x
        jsr emit
        inx
        cmp #EOL
        bne sr_copy
        jsr patch_stmt
        ldx spsave
        txs
        jmp line_done

s_exp4  jsr numexpr
        jsr comma
s_exp3  jsr numexpr
        jsr comma
s_exp2  jsr numexpr
        jsr comma
s_exp1  jmp numexpr

s_str1  jmp strexpr

s_optexp
        jsr at_end
        beq so_done
        jmp numexpr
s_optstr
        jsr at_end
        beq so_done
        jmp strexpr
so_done rts

; CLOSE #n
s_hash  lda #'#'
        ldx #TOK_HASH
        jsr expect
        jmp numexpr

; STATUS #n,var   GET #n,var
s_status
        jsr s_hash
        jsr comma
s_nvar  jsr scan_var
        lda vtype
        bne sn_fail
        jmp find_var
sn_fail jmp syn_fail

; NOTE #n,var,var   POINT #n,var,var
s_note  jsr s_status
        jsr comma
        jmp s_nvar

; PUT #n,exp
s_put   jsr s_hash
        jsr comma
        jmp numexpr

; LOCATE x,y,var
s_locate
        jsr numexpr
        jsr comma
        jsr numexpr
        jsr comma
        jmp s_nvar

; OPEN #n,exp,exp,string
s_open  jsr s_hash
        jsr comma
        jsr numexpr
        jsr comma
        jsr numexpr
        jsr comma
        jmp strexpr

; XIO exp,#n,exp,exp,string
s_xio   jsr numexpr
        jsr comma
        jmp s_open

; LET var=exp
s_let   jsr scan_var
        jsr find_var
        lda vtype
        bmi sl_str
        beq sl_num
        lda #TOK_ARRAY
        jsr emit
        jsr subscripts
sl_num  lda #'='
        ldx #TOK_LETNUM
        jsr expect
        jmp numexpr
sl_str  jsr str_subscript
        lda #'='
        ldx #TOK_LETSTR
        jsr expect
        jmp strexpr

; FOR var=exp TO exp [STEP exp]
s_for   jsr s_nvar
        lda #'='
        ldx #TOK_LETNUM
        jsr expect
        jsr numexpr
        lda #<kw_to
        ldy #>kw_to
        jsr match_kw
        bcs sf_fail
        lda #TOK_TO
        jsr emit
        jsr numexpr
        lda #<kw_step
        ldy #>kw_step
        jsr match_kw
        bcs sf_done
        lda #TOK_STEP
        jsr emit
        jmp numexpr
sf_done rts
sf_fail jmp syn_fail

; IF exp THEN line   IF exp THEN statement...
s_if    jsr numexpr
        lda #<kw_then
        ldy #>kw_then
        jsr match_kw
        bcs sf_fail
        lda #TOK_THEN
        jsr emit
        jsr skipsp
        jsr is_digit
        bcs si_stmt
        jmp numconst
si_stmt jsr patch_stmt          ;the IF ends here and a new statement follows
        jmp tk_stmt

; ON exp GOTO|GOSUB exp,exp...
s_on    jsr numexpr
        lda #<kw_goto
        ldy #>kw_goto
        jsr match_kw
        lda #TOK_GOTO_ON
        bcc so_list
        lda #<kw_gosub
        ldy #>kw_gosub
        jsr match_kw
        bcs sf_fail
        lda #TOK_GOSUB_ON
so_list jsr emit
so_next jsr numexpr
        jsr skipsp
        cmp #','
        bne sf_done
        jsr comma
        jmp so_next

; DIM A(exp[,exp]), B$(exp), ...
s_dim   inc dimmode
sd_next jsr scan_var
        jsr find_var
        lda vtype
        beq sd_fail             ;a plain variable cannot be dimensioned
        bmi sd_str
        lda #TOK_DIMARR
        bne sd_open
sd_str  lda #'('
        ldx #0
        jsr expect
        lda #TOK_DIMSTR
sd_open jsr emit
        jsr subscripts
        jsr skipsp
        cmp #','
        bne sd_done
        jsr comma
        jmp sd_next
sd_done dec dimmode
        rts
sd_fail jmp syn_fail

; INPUT [#n,|;] var,var...   READ var,var...
s_input jsr skipsp
        cmp #'#'
        bne s_read
        jsr s_hash
        jsr skipsp
        cmp #';'
        bne si_comma
        inc cix
        lda #TOK_SEMI
        jsr emit
        jmp s_read
si_comma
        jsr comma
s_read  jsr scan_var
        lda vtype
        cmp #$40
        beq sd_fail             ;not into an array element
        jsr find_var
        jsr skipsp
        cmp #','
        bne sp_done
        jsr comma
        jmp s_read

; PRINT [#n] then expressions, commas and semicolons in any number
s_print jsr skipsp
        cmp #'#'
        bne s_lprint
        jsr s_hash
        jmp sp_sep
s_lprint
sp_item jsr at_end
        beq sp_done
        cmp #','
        beq sp_sepc
        cmp #';'
        beq sp_sepc
        jsr anyexpr
sp_sep  jsr at_end              ;after a value: a separator or the end
        beq sp_done
        cmp #','
        beq sp_sepc
        cmp #';'
        bne sd_fail
sp_sepc inc cix
        cmp #','
        beq sp_c
        lda #TOK_SEMI
        dta $2C
sp_c    lda #TOK_COMMA
        jsr emit
        jmp sp_item
sp_done rts

; LIST [string][,] [line[,line]]
s_list  jsr at_end
        beq sp_done
        cmp #'"'
        beq sl_file
        jsr is_string_var
        bcs sl_lines
sl_file jsr strexpr
        jsr skipsp
        cmp #','
        bne sp_done
        jsr comma
sl_lines
        jsr numexpr
        jsr skipsp
        cmp #','
        bne sp_done
        jsr comma
        jmp numexpr

;---------------------------------------------------------------------------------------------
; Pieces shared by the statements.
;---------------------------------------------------------------------------------------------

; Z set if the statement ends here (: or end of line). A = the next character.
at_end  jsr skipsp
        cmp #':'
        beq ae_done
        cmp #EOL
ae_done rts

comma   lda #','
        ldx #TOK_COMMA
        jmp expect

; exp[,exp])  after the opening parenthesis of an array or a string
subscripts
        lda dimmode
        pha
        lda #0
        sta dimmode
        jsr numexpr
        jsr skipsp
        cmp #','
        bne su_close
        inc cix
        lda #TOK_SUBCOMMA
        jsr emit
        jsr numexpr
su_close
        pla
        sta dimmode
        lda #')'
        ldx #TOK_RPAREN
        jmp expect

; A string variable may be followed by (exp[,exp]).
str_subscript
        ldy cix
        lda lbuff,y
        cmp #'('
        bne ss_none
        inc cix
        lda #TOK_SUBSTR
        jsr emit
        jmp subscripts
ss_none rts

; Carry clear if a string variable's name starts at cix (letters and digits, then $).
is_string_var
        ldy cix
        lda lbuff,y
        jsr is_alpha
        bcs iv_no
iv_loop iny
        lda lbuff,y
        jsr is_alpha
        bcc iv_loop
        jsr is_digit
        bcc iv_loop
        cmp #'$'
        bne iv_no
        clc
        rts
iv_no   sec
        rts

;---------------------------------------------------------------------------------------------
; Expressions. The tokens stay in the order they were typed; the tokenizer only decides which
; token each symbol is: a comparison of strings has its own tokens, as do unary + and -, and
; each kind of opening parenthesis.
;
;   anyexpr  an expression of either type; returns its type in A ($00 number, $80 string)
;   numexpr  must be a number
;   strexpr  one string operand
;---------------------------------------------------------------------------------------------
numexpr jsr anyexpr
        bmi ne_fail
        rts
ne_fail jmp syn_fail

strexpr jsr operand
        bpl ne_fail
        rts

anyexpr lda #0
        sta mustnum
ae_unary
        jsr skipsp
        ldx #TOK_UPLUS
        cmp #'+'
        beq ae_un1
        ldx #TOK_UMINUS
        cmp #'-'
        beq ae_un1
        lda #<kw_not
        ldy #>kw_not
        jsr match_kw
        bcs ae_oper
        lda #TOK_NOT
        bne ae_un2
ae_un1  inc cix
        txa
ae_un2  jsr emit
        lda #1
        sta mustnum
        bne ae_unary
ae_oper lda mustnum
        pha
        jsr operand
        tax
        pla
        sta mustnum
        txa
        bpl ae_binop
        ; a string: alone it is a string expression, compared with another it is a number
        jsr skipsp
        jsr relop
        bcs ae_str
        adc #TOK_SLE-TOK_LE     ;(carry is clear) the string comparison tokens
        jsr emit
        jsr operand
        bpl ne_fail
        bmi ae_binop
ae_str  lda mustnum
        bne ne_fail
        lda #$80
        rts
ae_binop
        jsr skipsp
        jsr relop
        bcc ae_emit
        ldx #4
ae_arith
        cmp arith_chars,x
        beq ae_ar1
        dex
        bpl ae_arith
        lda #<kw_or
        ldy #>kw_or
        jsr match_kw
        lda #TOK_OR
        bcc ae_emit
        lda #<kw_and
        ldy #>kw_and
        jsr match_kw
        lda #TOK_AND
        bcc ae_emit
        lda #0                  ;no operator: the expression ends here, and it is a number
        rts
ae_ar1  inc cix
        txa
        clc
        adc #TOK_POWER
ae_emit jsr emit
        lda #1
        sta mustnum
        jmp ae_unary

arith_chars
        dta c'^*+-/'

; A comparison operator at cix (A = its first character)? Carry clear, consumed, and its
; numeric token in A if so; A unchanged if not.
relop   ldy cix
        cmp #'='
        beq ro_eq
        cmp #'<'
        beq ro_lt
        cmp #'>'
        beq ro_gt
        sec
        rts
ro_eq   lda #TOK_EQ
        bne ro_one
ro_lt   lda lbuff+1,y
        cmp #'='
        beq ro_le
        cmp #'>'
        beq ro_ne
        lda #TOK_LT
        bne ro_one
ro_le   lda #TOK_LE
        bne ro_two
ro_ne   lda #TOK_NE
        bne ro_two
ro_gt   lda lbuff+1,y
        cmp #'='
        bne ro_gt1
        lda #TOK_GE
        bne ro_two
ro_gt1  lda #TOK_GT
        bne ro_one
ro_two  inc cix
ro_one  inc cix
        clc
        rts

;---------------------------------------------------------------------------------------------
; One operand: a constant, a variable with its subscripts, a function call, or an expression
; in parentheses. Returns its type in A with the flags set from it.
;---------------------------------------------------------------------------------------------
operand jsr skipsp
        cmp #'"'
        bne op_num
        jsr strconst
        lda #$80
        rts
op_num  cmp #'.'
        beq op_const
        jsr is_digit
        bcs op_paren
op_const
        jsr numconst
        lda #0
        rts
op_paren
        cmp #'('
        bne op_name
        inc cix
        lda #TOK_LPAREN
        jsr emit
        jsr numexpr
        lda #')'
        ldx #TOK_RPAREN
        jsr expect
        lda #0
        rts
op_name jsr is_alpha
        bcc op_func
        jmp syn_fail

; a function is its name followed at once by (
op_func lda #<function_names
        sta ptr2
        lda #>function_names
        sta ptr2+1
        ldx #0
of_try  stx count
        ldx cix
        ldy #0
        lda (ptr2),y
        beq op_var              ;end of the table
of_cmp  lda (ptr2),y
        and #$7F
        cmp lbuff,x
        bne of_next
        inx
        lda (ptr2),y
        bmi of_paren
        iny
        bne of_cmp
of_paren
        lda lbuff,x
        cmp #'('
        beq of_found
of_next ldy #0
of_skip lda (ptr2),y
        iny
        asl
        bcc of_skip
        tya
        clc
        adc ptr2
        sta ptr2
        bcc of_inc
        inc ptr2+1
of_inc  ldx count
        inx
        bne of_try
of_found
        inx
        stx cix
        lda count
        clc
        adc #FIRST_FUNCTION
        jsr emit
        lda #TOK_FUNC
        jsr emit
        ldx count
        lda function_type,x
        pha
        lda function_arg,x
        beq of_numarg
        cmp #1
        beq of_strarg
of_list jsr numexpr             ;USR(address, argument, ...)
        jsr skipsp
        cmp #','
        bne of_close
        inc cix
        lda #TOK_SUBCOMMA       ;the commas between arguments use the subscript comma
        jsr emit
        jmp of_list
of_strarg
        jsr strexpr
        jmp of_close
of_numarg
        jsr numexpr
of_close
        lda #')'
        ldx #TOK_RPAREN
        jsr expect
        pla
        rts

op_var  jsr scan_var
        jsr find_var
        lda vtype
        beq ov_done
        bmi ov_str
        lda #TOK_ARRAY
        jsr emit
        jsr subscripts
        lda #0
        rts
ov_str  jsr str_subscript
        lda #$80
ov_done rts
