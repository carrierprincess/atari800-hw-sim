;---------------------------------------------------------------------------------------------
; Expression evaluator.
;
; The tokens of an expression are in the order they were typed, so this is an operator
; precedence evaluator with two stacks sharing the 256 byte page at lomem: arguments grow up
; from the bottom, eight bytes each in the layout of a variable table entry (type, variable
; number, six bytes of value), and operators grow down from the top.
;
; Order of evaluation, tightest first: string comparisons; unary + and -; ^; * and /; + and -;
; numeric comparisons; NOT; AND; OR; assignment. (So -2^2 is 4 and NOT A=B is NOT (A=B), as
; in Atari BASIC.)
;
; eval stops at the first token that is not part of an expression and leaves exidx on it.
;---------------------------------------------------------------------------------------------
eval    lda #0
        sta argsp
        ldy #$FF
        sty opsp
        sta (lomem),y           ;the bottom of the operator stack: token 0
ev_next ldy exidx
        lda (stmcur),y
        bpl ev_tok
        jmp ev_var
ev_tok  cmp #TOK_CNUM
        bne ev_tok1
        jmp ev_num
ev_tok1 cmp #TOK_CSTR
        bne ev_tok2
        jmp ev_str
ev_tok2 cmp #FIRST_FUNCTION
        bcs ev_push             ;a function waits for its closing parenthesis
        cmp #TOK_LE
        bcs ev_oper
        jmp ev_end              ;anything below the operators ends the expression
ev_oper
        sta optok
        inc exidx
        cmp #TOK_RPAREN
        bne ev_bin
        jmp ev_close
ev_bin  tax
        lda precedence-TOK_COMMA,x
        beq ev_push1            ;an opening parenthesis of some kind
        cmp #PREC_UNARY
        beq ev_push1            ;prefix operators have nothing on their left to finish
        cmp #PREC_NOT
        beq ev_push1
        sta etmp                ;finish everything on the stack that binds at least as tightly
ev_pop  ldy opsp
        lda (lomem),y
        tax
        cpx #TOK_LE
        bcc ev_push1
        cpx #FIRST_FUNCTION
        bcs ev_push1
        lda precedence-TOK_COMMA,x
        cmp etmp
        bcc ev_push1
        inc opsp
        lda optok               ;the operator that is waiting to go on the stack
        pha
        lda etmp
        pha
        txa
        jsr do_operator
        pla
        sta etmp
        pla
        sta optok
        jmp ev_pop
ev_push inc exidx
        sta optok
ev_push1
        dec opsp
        ldy opsp
        cpy argsp
        bcc ev_deep
        lda optok
        sta (lomem),y
        jmp ev_next
ev_deep lda #10                 ;the expression is too complex for the stack
        jmp error

ev_var  and #$7F
        jsr var_address
        ldx #8
        jsr push_ptr1
        inc exidx
        jmp ev_next

ev_num  iny
        tya
        clc
        adc stmcur
        sta ptr1
        lda stmcur+1
        adc #0
        sta ptr1+1
        ldy argsp
        lda #0
        sta (lomem),y
        iny
        sta (lomem),y
        iny
        sty argsp
        ldx #6
        jsr push_ptr1
        clc
        lda exidx
        adc #7
        sta exidx
        jmp ev_next

; a string constant: type $83, then address and length
ev_str  iny
        lda (stmcur),y          ;length
        sta etmp
        iny
        tya
        clc
        adc stmcur
        tax
        lda stmcur+1
        adc #0
        pha
        ldy argsp
        lda #$83
        sta (lomem),y
        iny
        iny
        txa
        sta (lomem),y
        iny
        pla
        sta (lomem),y
        iny
        lda etmp
        sta (lomem),y
        iny
        lda #0
        sta (lomem),y
        clc
        lda argsp
        adc #8
        sta argsp
        clc
        lda exidx
        adc #2
        adc etmp
        sta exidx
        jmp ev_next

; a closing parenthesis: finish what is inside it, then what the parenthesis belonged to
ev_close
        ldy opsp
        lda (lomem),y
        inc opsp
        cmp #TOK_LPAREN
        beq ev_cnext
        tax
        lda precedence-TOK_COMMA,x
        beq ev_ctodo
        txa
        jsr do_operator
        jmp ev_close
ev_cnext
        jmp ev_next
ev_ctodo
        lda #17                 ;functions, arrays and substrings are not written yet
        jmp error

; the end: finish every operator that is still waiting
ev_end  ldy opsp
        lda (lomem),y
        beq ev_done
        inc opsp
        jsr do_operator
        jmp ev_end
ev_done rts

;---------------------------------------------------------------------------------------------
; Stack and variable helpers.
;---------------------------------------------------------------------------------------------

; ptr1 = address of variable A's entry in the value table
var_address
        ldx #0
        stx ptr1+1
        asl
        rol ptr1+1
        asl
        rol ptr1+1
        asl
        rol ptr1+1
        clc
        adc vvtp
        sta ptr1
        lda ptr1+1
        adc vvtp+1
        sta ptr1+1
        rts

; append X bytes from (ptr1) to the argument stack
push_ptr1
        stx tmp1
        ldx #0
        stx tmp2
pp_loop ldy tmp2
        lda (ptr1),y
        ldy argsp
        sta (lomem),y
        inc argsp
        inc tmp2
        dec tmp1
        bne pp_loop
        rts

; push FR0 as a number
push_fr0
        ldy argsp
        lda #0
        sta (lomem),y
        iny
        sta (lomem),y
        iny
        ldx #0
pf_loop lda fr0,x
        sta (lomem),y
        iny
        inx
        cpx #6
        bne pf_loop
        sty argsp
        rts

; pop a number into FR0 / FR1. A string where a number is needed cannot get past the
; tokenizer, so the type is not checked here.
pop_fr0 ldx #fr0
        dta $2C
pop_fr1 ldx #fr1
        sec
        lda argsp
        sbc #8
        sta argsp
        tay
        iny
        iny
        lda #6
        sta tmp1
po_loop lda (lomem),y
        sta 0,x
        iny
        inx
        dec tmp1
        bne po_loop
        rts

; evaluate a number into FR0
eval_num
        jsr eval
        jmp pop_fr0

; evaluate a whole number 0..65535 into FR0, FR0+1 (also A = low, X = high); error 3 otherwise
eval_int
        jsr eval_num
        jsr fpi
        bcs ei_bad
        lda fr0
        ldx fr0+1
        rts
ei_bad  lda #3
        jmp error

;---------------------------------------------------------------------------------------------
; Operators. A = the token.
;---------------------------------------------------------------------------------------------
do_operator
        sta optok
        sec
        sbc #TOK_LE
        tax
        lda oper_hi,x
        pha
        lda oper_lo,x
        pha
        rts

oper_lo dta <(o_rel-1),<(o_rel-1),<(o_rel-1),<(o_rel-1),<(o_rel-1),<(o_rel-1)
        dta <(o_todo-1),<(o_mul-1),<(o_add-1),<(o_sub-1),<(o_div-1)
        dta <(o_not-1),<(o_or-1),<(o_and-1),<(o_todo-1),<(o_todo-1)
        dta <(o_letnum-1),<(o_todo-1)
        dta <(o_todo-1),<(o_todo-1),<(o_todo-1),<(o_todo-1),<(o_todo-1),<(o_todo-1)
        dta <(o_uplus-1),<(o_uminus-1)
oper_hi dta >(o_rel-1),>(o_rel-1),>(o_rel-1),>(o_rel-1),>(o_rel-1),>(o_rel-1)
        dta >(o_todo-1),>(o_mul-1),>(o_add-1),>(o_sub-1),>(o_div-1)
        dta >(o_not-1),>(o_or-1),>(o_and-1),>(o_todo-1),>(o_todo-1)
        dta >(o_letnum-1),>(o_todo-1)
        dta >(o_todo-1),>(o_todo-1),>(o_todo-1),>(o_todo-1),>(o_todo-1),>(o_todo-1)
        dta >(o_uplus-1),>(o_uminus-1)

o_todo  lda #17
        jmp error

o_add   jsr pop_fr1
        jsr pop_fr0
        jsr fadd
        jmp o_done
o_sub   jsr pop_fr1
        jsr pop_fr0
        jsr fsub
        jmp o_done
o_mul   jsr pop_fr1
        jsr pop_fr0
        jsr fmul
        jmp o_done
o_div   jsr pop_fr1
        jsr pop_fr0
        jsr fdiv
o_done  bcs o_over
        jmp push_fr0
o_over  lda #11                 ;overflow, or division by zero
        jmp error

o_uplus rts
o_uminus
        ldy argsp               ;flip the sign of the number on top, unless it is zero
        dey
        dey
        dey
        dey
        dey
        dey
        lda (lomem),y
        beq om_done
        eor #$80
        sta (lomem),y
om_done rts

; comparisons: subtract and look at the sign
o_rel   jsr pop_fr1
        jsr pop_fr0
        jsr fsub
        ldx #1                  ;X = 0 less, 1 equal, 2 greater
        lda fr0
        beq or_have
        bmi or_less
        inx
        dta $2C
or_less ldx #0
or_have ldy optok
        lda rel_mask-TOK_LE,y
        and rel_bit,x
        ; fall into the truth value

; push 1 if A is nonzero, else 0
push_truth
        beq pt_zero
        jsr zfr0
        lda #$40
        sta fr0
        lda #$01
        sta fr0+1
        jmp push_fr0
pt_zero jsr zfr0
        jmp push_fr0
rel_bit dta 1,2,4               ;less, equal, greater
rel_mask
        dta 3,5,6,1,4,2         ;<=  <>  >=  <  >  =

o_not   jsr pop_fr0
        lda fr0
        beq on_true
        lda #0
        jmp push_truth
on_true lda #1
        jmp push_truth
o_and   jsr pop_fr1
        jsr pop_fr0
        lda fr0
        beq push_truth
        lda fr1
        jmp push_truth
o_or    jsr pop_fr1
        jsr pop_fr0
        lda fr0
        ora fr1
        jmp push_truth

; var = number: the variable's entry is under the value
o_letnum
        jsr pop_fr0
        sec
        lda argsp
        sbc #8
        sta argsp
        tay
        iny
        lda (lomem),y
        jsr var_address
        ldy #2
        ldx #0
ol_loop lda fr0,x
        sta (ptr1),y
        iny
        inx
        cpx #6
        bne ol_loop
        rts
