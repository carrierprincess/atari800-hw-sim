;---------------------------------------------------------------------------------------------
; The executor. stmcur points at a line; each statement is
;   offset of the next statement, statement token, operands
; and the statement's routine is entered with exidx at its first operand.
;---------------------------------------------------------------------------------------------
exec_line
        ldy #2
        lda (stmcur),y
        sta linelen
        iny
exec_stmt
        ldx #$FF                ;every statement starts with an empty processor stack
        txs
        cpy linelen
        bcs exec_next_line
        lda brkkey
        bne ex_run
        jmp x_break
ex_run
        lda (stmcur),y
        sta nxtstmt
        iny
        lda (stmcur),y
        iny
        sty exidx
        cmp #NUM_STATEMENTS
        bcs ex_other
        tax
        lda exec_lo,x
        sta ptr1
        lda exec_hi,x
        sta ptr1+1
        jsr tk_call
exec_resume
        ldy nxtstmt
        bne exec_stmt
ex_other
        cmp #TOK_ILET
        bne ex_garbage
        jsr x_let
        jmp exec_resume
ex_garbage
        lda #17                 ;a line that was stored with a syntax error
        jmp error

exec_next_line
        ldy #1
        lda (stmcur),y
        bmi ex_ready            ;the direct line is the last one
        clc
        lda stmcur
        adc linelen
        sta stmcur
        bcc ex_last
        inc stmcur+1
ex_last ldy #1                  ;running off the end of the program is END
        lda (stmcur),y
        bmi ex_end
        jmp exec_line
ex_end  jmp x_end
ex_ready
        jmp ready

x_skip  rts

; statements that are not written yet
x_todo  lda #17
        jmp error

x_new   jsr new_program
        jmp ready
