; sum.s - a test program for the FujiNet KIM-1 teletype proof (tests/fujinet_kim1.sh).
; Loaded at 0200 through the monitor's paper tape loader and started with "0200 G": adds 7 to
; $25 five times, keeps the sum at 0010, prints "SUM=" and the sum on the teletype through the
; monitor's own routines, and goes back to the monitor.
OUTCH   = $1EA0
PRTBYT  = $1E3B
CRLF    = $1E2F
START   = $1C4F

        .segment "HEADER"
        .word   $0200                   ; load address, low byte first

        .segment "CODE"
        cld
        clc
        lda     #$25
        ldx     #$05
add:    adc     #$07
        dex
        bne     add
        sta     $10
        jsr     CRLF
        ldx     #0
msg:    lda     text,x
        beq     done
        jsr     OUTCH
        inx
        bne     msg
done:   lda     $10
        jsr     PRTBYT
        jmp     START
text:   .byte   "SUM=", 0
