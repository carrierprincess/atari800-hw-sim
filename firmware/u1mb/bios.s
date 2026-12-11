; bios.s - startup firmware for the Ultimate1MB's flash, BIOS slot ($50000-$53FFF).
;
; The board maps this slot as the OS ROM after power-up and after every reset, with the
; configuration registers unlocked (AHRM 12.3). This firmware sets the board up for 1088K and
; hands over to the OS in slot 0 ($70000), the same OS the 130XE runs without the board:
;
;   $D5E0 SDXCTL = $80   internal cartridge (SDX) off, the external cartridge passed through
;   $D381 UAUX   = $E0   flash writes off; $D210-$D2FF stays POKEY's; VBXE decode off
;   $D382 UPBI   = $00   BASIC slot 0 ($60000: Atari BASIC rev C), game slot 0, PBI off
;   $D380 UCTL   = $93   1088K, OS slot 0, SDX module off, and lock
;
; The lock swaps this slot out for the OS, so the last store and the jump through the OS's reset
; vector run from a copy in RAM. The OS then starts as it would on a stock machine, and tells a
; cold start from a warm one by itself.
;
; What the board's own BIOS does and this one does not: a setup menu; settings kept in the
; DS1305 clock's battery-backed RAM; choosing among the four OS, BASIC and game slots; SpartaDOS X
; and its cartridge banks; PBI device emulation and the SIDE/IDE hard disk drivers; the PBI
; button; setting the clock; the stereo POKEY, Covox and VBXE decode bits; reflashing slots; a
; memory test; boot device choices; use of the cold-start flag (COLDF $D383).
;
; Build: firmware/u1mb/build.sh OUTDIR (ca65/ld65), which also composes a flash image.

        .setcpu "6502"

SDXCTL  = $D5E0
UCTL    = $D380
UAUX    = $D381
UPBI    = $D382
STUB    = $0480                         ; the RAM the hand-over runs from

        .segment "LOW"                  ; $C000-$CFFF: unused
        .res    $1000, $FF

        .segment "SELFTEST"             ; $5000-$57FF when the self-test ROM is enabled: unused
        .res    $0800, $FF

        .segment "HIGH"                 ; $D800-$FFFF
reset:  sei
        cld
        ldx     #$FF
        txs
        lda     #$80
        sta     SDXCTL
        lda     #$E0
        sta     UAUX
        lda     #$00
        sta     UPBI
        ldx     #stub_end - stub - 1
@copy:  lda     stub,x
        sta     STUB,x
        dex
        bpl     @copy
        jmp     STUB

; Runs at STUB: lock the configuration, then start the OS that has just appeared.
stub:   lda     #$93
        sta     UCTL
        jmp     ($FFFC)
stub_end:

nmi:
irq:    rti

        .segment "VECTORS"
        .word   nmi, reset, irq
