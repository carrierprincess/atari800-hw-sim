; ramtest.s - a RAM test for the FujiNet KIM-1 card, our own (tests/fujinet_kim1.sh). Loaded at
; 0200 through the monitor's paper tape loader and started from the monitor with "0200 G".
; Tests the card's RAM, $2000-$9FFF, in two passes: each byte written with its address's low byte
; XOR its high byte (XOR $FF on the second pass), then all of it read back. Prints
; "RAM 2000-9FFF OK" on the teletype, or "RAM BAD " and the first failing address, then goes
; back to the monitor.
OUTCH   = $1EA0
PRTBYT  = $1E3B
CRLF    = $1E2F
START   = $1C4F

PTR     = $D0                           ; address (user zero page)
SEED    = $D2
FIRST   = $20                           ; $2000
LAST    = $A0                           ; up to, not including, $A000

        .segment "HEADER"
        .word   $0200

        .segment "CODE"
        cld
        lda     #$00
        sta     SEED
pass:   jsr     fill
        jsr     check
        bcs     bad
        lda     SEED
        bne     ok
        lda     #$FF
        sta     SEED
        bne     pass
ok:     jsr     CRLF
        ldx     #0
okm:    lda     t_ok,x
        beq     done
        jsr     OUTCH
        inx
        bne     okm
done:   jmp     START
bad:    jsr     CRLF
        ldx     #0
badm:   lda     t_bad,x
        beq     bada
        jsr     OUTCH
        inx
        bne     badm
bada:   lda     PTR+1
        jsr     PRTBYT
        tya
        jsr     PRTBYT
        jmp     START

; the pattern for (PTR),Y into A
pattern:
        tya
        eor     PTR+1
        eor     SEED
        rts

fill:   lda     #FIRST
        sta     PTR+1
        lda     #0
        sta     PTR
        ldy     #0
f1:     jsr     pattern
        sta     (PTR),y
        iny
        bne     f1
        inc     PTR+1
        lda     PTR+1
        cmp     #LAST
        bne     f1
        rts

; carry set at the first byte that reads wrong, PTR+1 and Y its address
check:  lda     #FIRST
        sta     PTR+1
        ldy     #0
c1:     jsr     pattern
        cmp     (PTR),y
        bne     c_bad
        iny
        bne     c1
        inc     PTR+1
        lda     PTR+1
        cmp     #LAST
        bne     c1
        clc
        rts
c_bad:  sec
        rts

t_ok:   .byte   "RAM 2000-9FFF OK", 0
t_bad:  .byte   "RAM BAD ", 0
