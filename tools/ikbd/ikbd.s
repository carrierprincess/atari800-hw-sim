* ikbd.s - fujibench's own firmware for the Atari ST keyboard's HD6301V1 (its mask ROM).
*
* Written for fujibench from Atari's "Intelligent Keyboard (ikbd) Protocol" (revised 26 Feb 1985)
* and the HD6301V1 user's manual; assembled by asm6301.py into the 4096 byte ROM image
* ($F000-$FFFF). It is not Atari's ROM and holds none of its code.
*
* The keyboard board it runs on (src/blocks/atarist_keyboard):
*   P10-P17   the key matrix's rows, read (low = a key joins the row to a column held low)
*   P31-P37   matrix columns 0-6, driven (one low at a time)
*   P40-P47   matrix columns 7-14, driven; and, with P20 low and the port let go, the 74LS244
*             that puts the joystick lines on it: P40-P43 port 0 pins 1-4 (mouse XB, XA, YA,
*             YB), P44-P47 port 1 pins 1-4 (up, down, left, right); low = closed
*   P20       the 74LS244's enable, low to read the joystick lines
*   P21       port 0 pin 6: left mouse button / joystick 0 fire, low = pressed
*   P22       port 1 pin 6 and port 0 pin 9: joystick 1 fire / right mouse button
*   P23, P24  the SCI's receive and transmit lines, 7812.5 bit/s (E/128 with E = 1 MHz)
*
* Done: power-up and RESET ($80 $01) self test (RAM, ROM checksum) answered with $F0, then
* break codes for keys held down; key make/break codes; relative mouse reports with threshold;
* absolute mouse positioning with scale, interrogation, load, button actions; Y origin; pause
* and resume; mouse disable; joystick event reporting, interrogation mode and interrogation,
* joystick disable; the time-of-day clock (set with don't-care digits, interrogate); memory
* load, read and execute.
* Not done: mouse keycode mode ($0A is taken and stops mouse reports), joystick monitoring
* ($17), fire button monitoring ($18), joystick keycode mode ($19), status inquiries ($87-$9A),
* reset by a break on the line.

* ---------------------------------------------------------------- the chip's registers
DDR1    EQU $00
DDR2    EQU $01
PORT1   EQU $02
PORT2   EQU $03
DDR3    EQU $04
DDR4    EQU $05
PORT3   EQU $06
PORT4   EQU $07
TCSR    EQU $08
FRC     EQU $09
OCR     EQU $0B
RMCR    EQU $10
TRCSR   EQU $11
RDR     EQU $12
TDR     EQU $13

* ---------------------------------------------------------------- RAM ($80-$FF)
QHEAD   EQU $80         ; output queue: next byte to send
QTAIL   EQU $81         ;               next free place
CMD     EQU $82         ; command being received
CMDN    EQU $83         ; its parameter bytes still to come
CMDI    EQU $84         ; parameter bytes received
PARAMS  EQU $85         ; 6 bytes ($85-$8A)
LOADPTR EQU $8B         ; 2 bytes: memory load address
COL     EQU $8D         ; matrix column being scanned, 0-14
KEYS    EQU $8E         ; 15 bytes ($8E-$9C): rows seen closed in each column
MSX     EQU $9D         ; mouse X quadrature state
MSY     EQU $9E         ; mouse Y quadrature state
DX      EQU $9F         ; relative motion not yet reported
DY      EQU $A0
BTN     EQU $A1         ; buttons now: bit 1 left, bit 0 right
BTNPREV EQU $A2         ; as last reported
THX     EQU $A3
THY     EQU $A4
MMODE   EQU $A5         ; 0 relative, 1 absolute, 2 keycode, $80 disabled
YBOT    EQU $A6         ; Y=0 at the bottom
PAUSED  EQU $A7
CLOCK   EQU $A8         ; 6 bytes ($A8-$AD): YY MM DD hh mm ss, packed BCD
TICKS   EQU $AE         ; 10 ms ticks into the second
JMODE   EQU $AF         ; 0 event reporting, 1 interrogation, $80 disabled
JOY0    EQU $B0         ; port 0 is a joystick
JPREV0  EQU $B1
JPREV1  EQU $B2
JCUR0   EQU $B3
JCUR1   EQU $B4
BTNACT  EQU $B5         ; mouse button action
ABSX    EQU $B6         ; 2 bytes
ABSY    EQU $B8         ; 2 bytes
MAXX    EQU $BA         ; 2 bytes
MAXY    EQU $BC         ; 2 bytes
SCALEX  EQU $BE
SCALEY  EQU $BF
SCX     EQU $C0
SCY     EQU $C1
BCHG    EQU $C2         ; button changes since the last interrogation
RAW4    EQU $C3         ; port 4 as read through the 74LS244
TMP     EQU $C4
MASK    EQU $C5
KIDX    EQU $C6
NEWROW  EQU $C7
CHG     EQU $C8
STUCK   EQU $C9         ; the scan after reset: held keys send break codes
DELTA   EQU $CA
TMPW    EQU $CB         ; 2 bytes
QBUF    EQU $D0         ; 32 bytes ($D0-$EF); the stack is $F0-$FF
QMASK   EQU $1F

        ORG $F000

* ---------------------------------------------------------------- power-up and RESET
COLD    LDS #$FF
        CLRA
        LDX #CLOCK
COLD1   STAA 0,X                ; the clock starts at zero
        INX
        CPX #CLOCK+6
        BNE COLD1
WARM    SEI
        LDS #$FF
        CLRA
        STAA DDR1               ; rows in
        LDAA #$01
        STAA PORT2              ; 74LS244 off
        STAA DDR2               ; P20 out
        LDAA #$FF
        STAA PORT3
        STAA PORT4
        STAA DDR3               ; columns out, all high
        STAA DDR4
        LDAA #$05
        STAA RMCR               ; internal clock, E/128: 7812.5 bit/s
        LDAA #$0A
        STAA TRCSR              ; receive and transmit, no interrupts
* RAM test, all but the clock
        LDX #$0080
RAMT    CPX #CLOCK
        BCS RAMT1
        CPX #CLOCK+6
        BCS RAMT2
RAMT1   LDAA #$55
        STAA 0,X
        CMPA 0,X
        BNE HALT
        LDAA #$AA
        STAA 0,X
        CMPA 0,X
        BNE HALT
        CLR 0,X
RAMT2   INX
        CPX #$0100
        BNE RAMT
* ROM test: the 8-bit sum of $F000-$FFFF is zero
        CLRA
        LDX #$F000
ROMT    ADDA 0,X
        INX
        BNE ROMT
        TSTA
        BEQ INIT
HALT    BRA HALT                ; self test failed: nothing is sent

INIT    LDAA #1
        STAA THX
        STAA THY
        STAA SCALEX
        STAA SCALEY
        LDAA TCSR
        LDD FRC
        ADDD #10000
        STD OCR                 ; the 10 ms tick
        LDAA #$F0
        JSR ENQ                 ; self test passed
        LDAA #1
        STAA STUCK
        LDAB #15
INIT1   PSHB
        JSR SCAN
        PULB
        DECB
        BNE INIT1
        CLR STUCK
        JSR READJ
        LDAA RAW4
        ANDA #3
        STAA MSX
        JSR YSTATE
        STAA MSY
        JSR BUTTONS
        STAA BTN
        STAA BTNPREV

* ---------------------------------------------------------------- main loop
MAIN    JSR MOUSE
        JSR SCAN
        JSR RXPOLL
        JSR TXPOLL
        JSR TICK
        BRA MAIN

* ---------------------------------------------------------------- output queue
* ENQ: A into the queue (dropped when full). Keeps B and X.
ENQ     PSHB
        PSHX
        LDAB QTAIL
        LDX #QBUF
        ABX
        STAA 0,X
        INCB
        ANDB #QMASK
        CMPB QHEAD
        BEQ ENQ1
        STAB QTAIL
ENQ1    PULX
        PULB
        RTS

* QFREE: B = free places in the queue.
QFREE   LDAB QHEAD
        SUBB QTAIL
        DECB
        ANDB #QMASK
        RTS

TXPOLL  TST PAUSED
        BNE TXP1
        LDAA TRCSR
        BITA #$20
        BEQ TXP1
        LDAB QHEAD
        CMPB QTAIL
        BEQ TXP1
        LDX #QBUF
        ABX
        LDAA 0,X
        STAA TDR
        INCB
        ANDB #QMASK
        STAB QHEAD
TXP1    RTS

* ---------------------------------------------------------------- 10 ms tick, clock
TICK    LDAA TCSR
        BITA #$40
        BEQ TICK1
        LDD OCR
        ADDD #10000
        STD OCR                 ; clears OCF
        INC TICKS
        LDAA TICKS
        CMPA #100
        BNE TICK1
        CLR TICKS
        JSR SECOND
TICK1   RTS

SECOND  LDAA CLOCK+5
        ADDA #1
        DAA
        STAA CLOCK+5
        CMPA #$60
        BNE SEC9
        CLR CLOCK+5
        LDAA CLOCK+4
        ADDA #1
        DAA
        STAA CLOCK+4
        CMPA #$60
        BNE SEC9
        CLR CLOCK+4
        LDAA CLOCK+3
        ADDA #1
        DAA
        STAA CLOCK+3
        CMPA #$24
        BNE SEC9
        CLR CLOCK+3
        JSR MDAYS
        STAA TMP
        LDAA CLOCK+2
        CMPA TMP
        BCC SEC1
        ADDA #1
        DAA
        STAA CLOCK+2
        RTS
SEC1    LDAA #1
        STAA CLOCK+2
        LDAA CLOCK+1
        CMPA #$12
        BCC SEC2
        ADDA #1
        DAA
        STAA CLOCK+1
        RTS
SEC2    LDAA #1
        STAA CLOCK+1
        LDAA CLOCK
        ADDA #1
        DAA
        STAA CLOCK
SEC9    RTS

* MDAYS: A = the days of the month in CLOCK+1 (packed BCD)
MDAYS   LDAB CLOCK+1
        BEQ MD31
        CMPB #$12
        BHI MD31
        CMPB #$10
        BCS MD1
        SUBB #6
MD1     CMPB #2
        BNE MD2
        LDAB CLOCK              ; February: a leap year when YY is a multiple of 4
        LSRB
        LSRB
        LSRB
        LSRB
        LDAA #10
        MUL
        LDAA CLOCK
        ANDA #$0F
        ABA
        ANDA #3
        BNE MD28
        LDAA #$29
        RTS
MD28    LDAA #$28
        RTS
MD2     LDX #MLEN-1
        ABX
        LDAA 0,X
        RTS
MD31    LDAA #$31
        RTS
MLEN    FCB $31,$28,$31,$30,$31,$30,$31,$31,$30,$31,$30,$31

* ---------------------------------------------------------------- joystick lines
* READJ: RAW4 = port 4 through the 74LS244 (low = closed).
READJ   CLRA
        STAA DDR4               ; let go of the columns
        AIM #$FE,PORT2          ; 74LS244 on
        LDAA PORT4
        OIM #$01,PORT2          ; off
        LDAB #$FF
        STAB DDR4
        STAA RAW4
        RTS

* BUTTONS: A = bit 1 left button (P21 low), bit 0 right button (P22 low)
BUTTONS LDAB PORT2
        CLRA
        BITB #$02
        BNE BUT1
        ORAA #$02
BUT1    BITB #$04
        BNE BUT2
        ORAA #$01
BUT2    RTS

* YSTATE: A = the Y quadrature state: YA (P42) in bit 1, YB (P43) in bit 0
YSTATE  LDAA RAW4
        LSRA
        ANDA #$02
        STAA TMP
        LDAA RAW4
        LSRA
        LSRA
        LSRA
        ANDA #$01
        ORAA TMP
        RTS

* Quadrature: the step from state old (bits 3-2) to new (bits 1-0); XA/YA leading is +1.
QTAB    FCB 0,$FF,1,0, 1,0,0,$FF, $FF,0,0,1, 0,1,$FF,0

* QSTEP: A = old state, B = new state; A = the step (-1, 0, 1)
QSTEP   ASLA
        ASLA
        ABA
        TAB
        LDX #QTAB
        ABX
        LDAA 0,X
        RTS

* ---------------------------------------------------------------- mouse and joysticks
MOUSE   JSR READJ
        JSR BUTTONS
        STAA BTN
        TST JOY0
        BNE MJ
        LDAA MMODE
        BMI MJ
* X axis
        LDAB RAW4
        ANDB #3
        LDAA MSX
        STAB MSX
        JSR QSTEP
        TSTA
        BEQ MY
        STAA DELTA
        JSR ADDDX
        JSR ABSXMV
* Y axis
MY      JSR YSTATE
        TAB
        LDAA MSY
        STAB MSY
        JSR QSTEP
        TSTA
        BEQ MREP
        TST YBOT
        BEQ MY1
        NEGA
MY1     STAA DELTA
        JSR ADDDY
        JSR ABSYMV
MREP    LDAA MMODE
        BEQ REL
        CMPA #1
        BNE MDONE
        JSR ABSBTN
        BRA MDONE
REL     JSR RELREP
MDONE
MJ      JMP JOYS

* ADDDX / ADDDY: add DELTA to DX / DY, held within -128..127
ADDDX   LDX #DX
        BRA ADDD1
ADDDY   LDX #DY
ADDD1   LDAA DELTA
        BMI ADDD2
        LDAA 0,X
        CMPA #$7F
        BEQ ADDD3
        INC 0,X
        RTS
ADDD2   LDAA 0,X
        CMPA #$80
        BEQ ADDD3
        DEC 0,X
ADDD3   RTS

* ABSXMV / ABSYMV: in absolute mode, one step of DELTA in the scaled coordinate for every
* SCALEX / SCALEY clicks, held within 0..MAXX / MAXY.
ABSXMV  LDAA MMODE
        CMPA #1
        BNE ABSM9
        INC SCX
        LDAA SCX
        CMPA SCALEX
        BCS ABSM9
        CLR SCX
        LDX #ABSX
        BRA ABSSTEP
ABSYMV  LDAA MMODE
        CMPA #1
        BNE ABSM9
        INC SCY
        LDAA SCY
        CMPA SCALEY
        BCS ABSM9
        CLR SCY
        LDX #ABSY
ABSSTEP LDAA DELTA              ; X = the coordinate; its maximum is 4 bytes on
        BMI ABSDN
        LDD 0,X
        SUBD 4,X
        BCC ABSM9
        LDD 0,X
        ADDD #1
        STD 0,X
        RTS
ABSDN   LDD 0,X
        BEQ ABSM9
        SUBD #1
        STD 0,X
ABSM9   RTS

* RELREP: send a relative report when motion passes the threshold or a button changes.
RELREP  TST PAUSED
        BNE RELR9
        LDAA BTNACT
        BITA #$04
        BEQ RELR1
        JSR BTNKEYS
        BRA RELR2
RELR1   LDAA BTN
        CMPA BTNPREV
        BNE RELSEND
RELR2   LDAA DX
        BEQ RELR3
        BPL RELR4
        NEGA
RELR4   CMPA THX
        BCC RELSEND
RELR3   LDAA DY
        BEQ RELR9
        BPL RELR5
        NEGA
RELR5   CMPA THY
        BCC RELSEND
RELR9   RTS
RELSEND JSR QFREE
        CMPB #3
        BCS RELR9
        LDAA BTN
        STAA BTNPREV
        ORAA #$F8
        JSR ENQ
        LDAA DX
        JSR ENQ
        LDAA DY
        JSR ENQ
        CLR DX
        CLR DY
        RTS

* BTNKEYS: mouse buttons acting as keys: $74 left, $75 right (make, and break with bit 7)
BTNKEYS LDAA BTN
        EORA BTNPREV
        BEQ BTNK9
        JSR QFREE
        CMPB #2
        BCS BTNK9
        LDAA BTN
        EORA BTNPREV
        BITA #$02
        BEQ BTNK1
        LDAA #$74
        LDAB BTN
        BITB #$02
        BNE BTNK0
        ORAA #$80
BTNK0   JSR ENQ
BTNK1   LDAA BTN
        EORA BTNPREV
        BITA #$01
        BEQ BTNK2
        LDAA #$75
        LDAB BTN
        BITB #$01
        BNE BTNK3
        ORAA #$80
BTNK3   JSR ENQ
BTNK2   LDAA BTN
        STAA BTNPREV
BTNK9   RTS

* ABSBTN: absolute mode button changes: remember them, report if the button action asks.
ABSBTN  LDAA BTN
        EORA BTNPREV
        BEQ ABSB9
        STAA TMP                ; changed buttons
        BITA #$02
        BEQ ABSB2
        LDAA BTN
        BITA #$02
        BEQ ABSB1
        OIM #$04,BCHG           ; left down
        BRA ABSB2
ABSB1   OIM #$08,BCHG           ; left up
ABSB2   LDAA TMP
        BITA #$01
        BEQ ABSB4
        LDAA BTN
        BITA #$01
        BEQ ABSB3
        OIM #$01,BCHG           ; right down
        BRA ABSB4
ABSB3   OIM #$02,BCHG           ; right up
ABSB4   LDAA BTN                ; a press reports when bit 0, a release when bit 1 of the action
        COMA
        ANDA BTNPREV            ; released buttons
        BEQ ABSB5
        TIM #$02,BTNACT
        BNE ABSB6
ABSB5   LDAA BTNPREV
        COMA
        ANDA BTN                ; pressed buttons
        BEQ ABSB7
        TIM #$01,BTNACT
        BEQ ABSB7
ABSB6   JSR ABSREP
ABSB7   LDAA BTN
        STAA BTNPREV
ABSB9   RTS

* ABSREP: $F7, the button changes, X, Y
ABSREP  JSR QFREE
        CMPB #6
        BCS ABSR9
        LDAA #$F7
        JSR ENQ
        LDAA BCHG
        JSR ENQ
        CLR BCHG
        LDAA ABSX
        JSR ENQ
        LDAA ABSX+1
        JSR ENQ
        LDAA ABSY
        JSR ENQ
        LDAA ABSY+1
        JSR ENQ
ABSR9   RTS

* JOYS: the joystick states and their events
JOYS    LDAA RAW4
        COMA
        LSRA
        LSRA
        LSRA
        LSRA
        STAA JCUR1
        LDAB MMODE              ; joystick 1's fire is its own when port 0 is not a mouse
        BMI JOYS1
        TST JOY0
        BEQ JOYS2
JOYS1   LDAB BTN
        BITB #$01
        BEQ JOYS2
        OIM #$80,JCUR1
JOYS2   LDAA RAW4
        COMA
        ANDA #$0F
        STAA JCUR0
        LDAB BTN
        BITB #$02
        BEQ JOYS3
        OIM #$80,JCUR0
JOYS3   TST JMODE
        BNE JOYS9
        JSR QFREE
        CMPB #2
        BCS JOYS9
        TST JOY0
        BEQ JOYS4
        LDAA JCUR0
        CMPA JPREV0
        BEQ JOYS4
        STAA JPREV0
        LDAA #$FE
        JSR ENQ
        LDAA JCUR0
        JSR ENQ
        RTS
JOYS4   LDAA JCUR1
        CMPA JPREV1
        BEQ JOYS9
        STAA JPREV1
        LDAA #$FF
        JSR ENQ
        LDAA JCUR1
        JSR ENQ
JOYS9   RTS

* ---------------------------------------------------------------- key matrix
* SCAN: one column: its make and break codes for every row that changed.
SCAN    LDAB COL
        CMPB #7
        BCC SCAN2
        LDAA #$02
SCAN1   TSTB
        BEQ SCAN1E
        ASLA
        DECB
        BRA SCAN1
SCAN1E  COMA
        STAA PORT3
        LDAA #$FF
        STAA PORT4
        BRA SCAN4
SCAN2   SUBB #7
        LDAA #$01
SCAN3   TSTB
        BEQ SCAN3E
        ASLA
        DECB
        BRA SCAN3
SCAN3E  COMA
        STAA PORT4
        LDAA #$FF
        STAA PORT3
SCAN4   LDAA PORT1
        COMA                    ; rows closed
        LDAB #$FF
        STAB PORT3
        STAB PORT4
        STAA NEWROW
        LDAB COL
        LDX #KEYS
        ABX
        EORA 0,X
        BEQ SCAN9
        STAA CHG
        LDAA COL
        ASLA
        ASLA
        ASLA
        STAA KIDX
        LDAA #1
        STAA MASK
SCAN5   LDAA CHG
        ANDA MASK
        BEQ SCAN8
        JSR QFREE
        TSTB
        BEQ SCAN9               ; no room: seen again next time
        LDAB KIDX
        LDX #KMAP
        ABX
        LDAA 0,X
        BEQ SCAN7               ; no key there
        TST STUCK
        BNE SCAN6
        LDAB NEWROW
        ANDB MASK
        BNE SCANMK
SCAN6   ORAA #$80
SCANMK  JSR ENQ
SCAN7   LDAB COL
        LDX #KEYS
        ABX
        LDAA 0,X
        EORA MASK
        STAA 0,X
SCAN8   INC KIDX
        ASL MASK
        BNE SCAN5
SCAN9   INC COL
        LDAA COL
        CMPA #15
        BCS SCANR
        CLR COL
SCANR   RTS

* The scan code of each key by column (P31-P37, P40-P47) and row (P10-P17): Atari keyboard
* C070075, with the codes of the ikbd protocol's appendix A. 0: no key.
KMAP    FCB $00,$00,$00,$00,$1D,$00,$00,$00     ; column 0
        FCB $3B,$00,$00,$00,$00,$2A,$00,$00     ; 1
        FCB $3C,$00,$00,$00,$00,$00,$38,$00     ; 2
        FCB $3D,$00,$00,$00,$00,$00,$00,$36     ; 3
        FCB $3E,$01,$02,$0F,$10,$1E,$60,$2C     ; 4
        FCB $3F,$03,$04,$11,$12,$1F,$20,$2D     ; 5
        FCB $40,$05,$06,$13,$14,$21,$2E,$2F     ; 6
        FCB $41,$07,$08,$15,$22,$23,$30,$31     ; 7
        FCB $42,$09,$0A,$16,$17,$24,$25,$32     ; 8
        FCB $43,$0B,$0C,$18,$19,$26,$33,$39     ; 9
        FCB $44,$0D,$29,$1A,$1B,$27,$34,$3A     ; 10
        FCB $62,$0E,$53,$52,$2B,$1C,$28,$35     ; 11
        FCB $61,$48,$47,$4B,$50,$4D,$6D,$70     ; 12
        FCB $63,$64,$67,$68,$6A,$6B,$6E,$71     ; 13
        FCB $65,$66,$69,$4A,$6C,$4E,$6F,$72     ; 14

* ---------------------------------------------------------------- commands
RXPOLL  LDAA TRCSR
        BITA #$C0
        BEQ RXP9
        LDAB RDR                ; clears RDRF / ORFE
        BITA #$40
        BNE RXP9                ; framing or overrun error: dropped
        TBA
        TST CMDN
        BNE RXPARAM
        CLR PAUSED              ; any command resumes output
        STAA CMD
        CLR CMDI
        CMPA #$80
        BNE RXP1
        LDAB #1
        BRA RXP3
RXP1    CMPA #$22
        BHI RXP2
        LDX #CMDLEN
        TAB
        ABX
        LDAB 0,X
        BRA RXP3
RXP2    CLRB
RXP3    STAB CMDN
        BNE RXP9
        JMP EXEC
RXP9    RTS
RXPARAM LDAB CMD
        CMPB #$FE
        BEQ RXLOAD
        LDAB CMDI
        LDX #PARAMS
        ABX
        STAA 0,X
        INC CMDI
        DEC CMDN
        BNE RXP9
        JMP EXEC
RXLOAD  LDX LOADPTR             ; memory load: the data bytes
        STAA 0,X
        INX
        STX LOADPTR
        DEC CMDN
        RTS

* Parameter bytes of commands $00-$22
CMDLEN  FCB 0,0,0,0,0,0,0,1, 0,4,2,2,2,0,5,0
        FCB 0,0,0,0,0,0,0,1, 0,6,0,6,0,0,0,0
        FCB 3,2,2

EXEC    LDAA CMD
        CMPA #$80
        BNE EX07
        LDAA PARAMS
        CMPA #$01
        BNE EXR
        JMP WARM
EX07    CMPA #$07
        BNE EX08
        LDAA PARAMS
        STAA BTNACT
EXR     RTS
EX08    CMPA #$08
        BNE EX09
        CLR MMODE
        CLR JOY0
        CLR DX                  ; motion from before the mode starts is not reported
        CLR DY
        RTS
EX09    CMPA #$09
        BNE EX0A
        LDAA #1
        STAA MMODE
        CLR JOY0
        LDD PARAMS
        STD MAXX
        LDD PARAMS+2
        STD MAXY
        CLRA
        CLRB
        STD ABSX
        STD ABSY
        RTS
EX0A    CMPA #$0A
        BNE EX0B
        LDAA #2
        STAA MMODE
        CLR JOY0
        RTS
EX0B    CMPA #$0B
        BNE EX0C
        LDD PARAMS
        STAA THX
        STAB THY
        RTS
EX0C    CMPA #$0C
        BNE EX0D
        LDD PARAMS
        STAA SCALEX
        STAB SCALEY
        RTS
EX0D    CMPA #$0D
        BNE EX0E
        LDAA MMODE
        CMPA #1
        BNE EXR
        JMP ABSREP
EX0E    CMPA #$0E
        BNE EX0F
        LDD PARAMS+1
        STD ABSX
        LDD PARAMS+3
        STD ABSY
        RTS
EX0F    CMPA #$0F
        BNE EX10
        LDAA #1
        STAA YBOT
        RTS
EX10    CMPA #$10
        BNE EX12
        CLR YBOT
        RTS
EX12    CMPA #$12
        BNE EX13
        LDAA #$80
        STAA MMODE
        RTS
EX13    CMPA #$13
        BNE EX14
        LDAA #1
        STAA PAUSED
        RTS
EX14    CMPA #$14
        BNE EX15
        CLR JMODE
        LDAA #1
        STAA JOY0
        RTS
EX15    CMPA #$15
        BNE EX16
        LDAA #1
        STAA JMODE
        STAA JOY0
        RTS
EX16    CMPA #$16
        BNE EX1A
        JSR QFREE
        CMPB #3
        BCS EXR2
        LDAA #$FD
        JSR ENQ
        LDAA JCUR0
        JSR ENQ
        LDAA JCUR1
        JMP ENQ
EX1A    CMPA #$1A
        BNE EX1B
        LDAA #$80
        STAA JMODE
EXR2    RTS
EX1B    CMPA #$1B
        BNE EX1C
        LDX #0
        CLRB
EX1B1   PSHB
        LDX #PARAMS
        ABX
        LDAA 0,X                ; the new byte
        LDX #CLOCK
        ABX
        TAB
        ANDB #$F0
        CMPB #$90
        BHI EX1B2               ; not a BCD digit: keep the old one
        LDAB 0,X
        ANDB #$0F
        STAB 0,X
        ANDA #$F0
        ORAA 0,X
        STAA 0,X
        PULB
        PSHB
        LDX #PARAMS
        ABX
        LDAA 0,X
        LDX #CLOCK
        ABX
EX1B2   TAB
        ANDB #$0F
        CMPB #$09
        BHI EX1B3
        LDAB 0,X
        ANDB #$F0
        STAB 0,X
        ANDA #$0F
        ORAA 0,X
        STAA 0,X
EX1B3   PULB
        INCB
        CMPB #6
        BNE EX1B1
        RTS
EX1C    CMPA #$1C
        BNE EX20
        JSR QFREE
        CMPB #7
        BCS EXR3
        LDAA #$FC
        JSR ENQ
        LDX #CLOCK
EX1C1   LDAA 0,X
        JSR ENQ
        INX
        CPX #CLOCK+6
        BNE EX1C1
EXR3    RTS
EX20    CMPA #$20
        BNE EX21
        LDD PARAMS
        STD LOADPTR
        LDAA #$FE
        STAA CMD
        LDAA PARAMS+2
        STAA CMDN
        RTS
EX21    CMPA #$21
        BNE EX22
        JSR QFREE
        CMPB #8
        BCS EXR3
        LDAA #$F6
        JSR ENQ
        LDAA #$20
        JSR ENQ
        LDX PARAMS
        LDAB #6
EX211   LDAA 0,X
        JSR ENQ
        INX
        DECB
        BNE EX211
EXR4    RTS
EX22    CMPA #$22
        BNE EXR4
        LDX PARAMS
        JMP 0,X                 ; the subroutine returns to the main loop

* ---------------------------------------------------------------- interrupts (none enabled)
NOINT   RTI

        CHECKSUM

        ORG $FFEE
        FDB COLD                ; TRAP
        FDB NOINT               ; SCI
        FDB NOINT               ; TOF
        FDB NOINT               ; OCF
        FDB NOINT               ; ICF
        FDB NOINT               ; IRQ1
        FDB NOINT               ; SWI
        FDB NOINT               ; NMI
        FDB COLD                ; RESET
