; loader.s - the FujiNet KIM-1 card's loader ROM (FujiOS loader stub), served by the card at
; $C000 (docs/fujinet-kim1-card.md). Started from the monitor with "C000 G": asks the card who it
; is (mailbox IDENT) and what storage it has (STORAGE), loads bank 0 into the window, prints the
; answers on the teletype through the monitor's OUTCH, and goes back to the monitor.
OUTCH   = $1EA0
PRTBYT  = $1E3B
CRLF    = $1E2F
START   = $1C4F

CMD     = $DF00
STATUS  = $DF01
DEVICE  = $DF02
LENLO   = $DF07
ERRCODE = $DF09
BANK0   = $DF10
BANK1   = $DF11
BANK2   = $DF12
BUF     = $DF80
WINDOW  = $A000

PTR     = $D0                           ; text pointer (user zero page)

        .segment "CODE"
entry:  cld
        jsr     CRLF
        ldy     #<t_hello
        jsr     print
        ; IDENT from the card itself
        lda     #0
        sta     DEVICE
        lda     #$01
        jsr     call
        bcs     fail
        ldx     #0
ident:  cpx     LENLO
        beq     ident_end
        lda     BUF,x
        cmp     #$0D
        beq     ident_end
        jsr     OUTCH                   ; keeps X
        inx
        bne     ident
ident_end:
        jsr     CRLF
        ; STORAGE: the eMMC's sectors
        lda     #$02
        jsr     call
        bcs     fail
        ldy     #<t_emmc
        jsr     print
        lda     BUF+3
        jsr     PRTBYT
        lda     BUF+2
        jsr     PRTBYT
        lda     BUF+1
        jsr     PRTBYT
        lda     BUF+0
        jsr     PRTBYT
        ldy     #<t_sectors
        jsr     print
        jsr     CRLF
        ; bank 0 into the window: its first byte
        lda     #0
        sta     BANK2
        sta     BANK1
        sta     BANK0
        jsr     wait
        bcs     fail
        ldy     #<t_bank
        jsr     print
        lda     WINDOW
        jsr     PRTBYT
        jsr     CRLF
        ldy     #<t_ready
        jsr     print
        jsr     CRLF
        jmp     START

fail:   ldy     #<t_err
        jsr     print
        lda     ERRCODE
        jsr     PRTBYT
        jsr     CRLF
        jmp     START

; A command to the card in A: carry set when it ended in error.
call:   sta     CMD
wait:   lda     STATUS
        bmi     wait
        asl                             ; ERROR (bit 6) into bit 7 ...
        asl                             ; ... and into carry
        rts

; Prints the text at Y (low byte; the texts share one page), ending at 0.
print:  sty     PTR
        lda     #>texts
        sta     PTR+1
        ldy     #0
pr:     lda     (PTR),y
        beq     pr_end
        sty     PTR+2
        jsr     OUTCH
        ldy     PTR+2
        iny
        bne     pr
pr_end: rts

        .align  256
texts:
t_hello:   .byte "FUJIOS LOADER", 13, 10, 0
t_emmc:    .byte "EMMC ", 0
t_sectors: .byte " SECTORS", 0
t_bank:    .byte "BANK 0: ", 0
t_ready:   .byte "READY", 0
t_err:     .byte "CARD ERROR ", 0
