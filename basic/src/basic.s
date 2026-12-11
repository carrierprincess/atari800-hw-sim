; BASIC for the Atari 400/800/XL/XE: a cartridge compatible with Atari BASIC revision C.
;
; Compatible means the things a program or a disk can see: the token values, the tokenized
; line format, the variable name and value tables, the pointers in page zero ($80-$91), the
; SAVE/LOAD/LIST/ENTER file formats, the USR convention and the error numbers.
;
; Assemble with MADS:  mads src/basic.s -o:build/basic.rom

        opt h-f+

        icl 'system.inc'
        icl 'zeropage.inc'
        icl 'tokens.inc'

        org $A000

;---------------------------------------------------------------------------------------------
; Entry from the OS after power-on or SYSTEM RESET.
;---------------------------------------------------------------------------------------------
start   ldx #$FF
        txs
        cld
        lda loadflg             ;a LOAD that was interrupted leaves memory half written
        bne cold
        lda warmst              ;RESET with a program in memory keeps it
        bne warm
cold    jsr new_program
        lda #10
        sta ptabw               ;PRINT's comma columns
warm    jsr close_channels
        ; fall into the direct mode loop

;---------------------------------------------------------------------------------------------
; Direct mode: say READY, then take lines from the editor until one of them runs something.
;---------------------------------------------------------------------------------------------
ready   ldx #$FF
        txs
        lda #<msg_ready
        ldy #>msg_ready
        jsr print_msg
next_line
        jsr read_line
        bcs ready               ;BREAK or an error on the editor: start over
        jsr enter_line
        bcs next_line           ;nothing was stored
        lda linenum+1
        bpl next_line           ;a program line: wait for the next one
        jmp exec_line           ;a direct line runs at once

msg_ready
        dta $9B,c'READY',$9B,0

        icl 'memory.s'
        icl 'io.s'
        icl 'editor.s'
        icl 'tokenize.s'
        icl 'syntax.s'
        icl 'exec.s'
        icl 'eval.s'
        icl 'statements.s'
        icl 'list.s'
        icl 'names.s'

;---------------------------------------------------------------------------------------------
; Cartridge trailer: start address, "cartridge present", option byte (boot the disk first,
; then start the cartridge), init address.
;---------------------------------------------------------------------------------------------
cart_init
        rts

        org $BFFA
        dta a(start)
        dta $00
        dta $05
        dta a(cart_init)
