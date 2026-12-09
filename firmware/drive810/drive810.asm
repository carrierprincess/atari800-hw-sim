; drive810.asm - firmware for the Atari 810 disk drive side board.
;
; Written from the board wiring (6507 at 500 kHz, 6532, 6810, FD1771) as a replacement for
; the original 2K ROM. Build:
;   python3 tools/asm6502.py firmware/drive810/drive810.asm build/drive810.bin \
;           --origin 0x0800 --size 0x800 --listing build/drive810.lst
;
; Memory map (A12 is not decoded):
;   $0000-$0003  FD1771 registers, mirrored to $007F. The data bus is inverted: the CPU
;                writes the complement of every register value and reads the complement.
;   $0080-$00FF  6810 RAM: the sector buffer.
;   $0100-$017F  6532 RAM: variables and the stack ($01FF is its last byte).
;   $0300-$031F  6532 ports and timer.
;   $0800-$0FFF  this ROM.
;
; 6532 port A: 0 S101B, 1 spindle motor, 2 S101A (switches closed = 0), 4 write gate,
;              5 jumper, 6 INTRQ, 7 DRQ.
; 6532 port B: 0 serial DATA IN (to the computer), 1 READY, 2-5 stepper coils,
;              6 COMMAND (1 = asserted), 7 serial DATA OUT (1 = space).
; The 6532 timer interrupt output is the 1771's index pulse input: the 810 has no index
; sensor, so the firmware makes the index pulses it needs (only Write Track uses them).
;
; Serial timing: 19200 baud is 26 drive cycles per bit. A disk byte passes every 32 cycles.
; The routines marked TIMED depend on exact cycle counts and sit in the first page so their
; branches never cross a page.

; ---- hardware ---------------------------------------------------------------------------
FDC_CMD   = $00          ; write: command; read: status
FDC_TRK   = $01
FDC_SEC   = $02
FDC_DATA  = $03
PA        = $0300
DDRA      = $0301
PB        = $0302
DDRB      = $0303
TFLAGS    = $0305        ; read: bit 7 = timer flag
TIM1      = $0314        ; write: timer, /1, no interrupt (clears the flag, ends an index pulse)
TIM1024   = $0317        ; /1024, no interrupt
TIM1I     = $031C        ; /1, interrupt enabled (index pulse when it expires)
TIM1024I  = $031F        ; /1024, interrupt enabled

MOTOR     = $02          ; port A bit
PB_OUT    = $3D          ; port B outputs: DATA IN and the stepper coils

; FD1771 commands as the CPU writes them (complemented)
C_FORCE   = $D0 ^ $FF    ; force interrupt, no condition
C_READ    = $88 ^ $FF    ; read sector, IBM lengths, no delay
C_WRITE   = $A8 ^ $FF    ; write sector, IBM lengths, data mark FB
C_WTRACK  = $F0 ^ $FF    ; write track

; FD1771 status bits as the CPU reads them (complemented: a clear bit means the flag is set)
S_LOST    = $04
S_CRC     = $08
S_RNF     = $10
S_WPROT   = $40

; ---- RAM --------------------------------------------------------------------------------
BUF       = $0080        ; 128-byte sector buffer
RXCKS     = $0100        ; the 129th byte of a received data frame lands here
PBSH      = $0101        ; port B with DATA IN idle (mark) and the current coils
PBSH0     = $0102        ; the same with DATA IN low (space)
CURTRK    = $0103        ; track under the head
DEVID     = $0104        ; our serial device number ($31-$34)
CMDF      = $0105        ; command frame: device, command, aux1, aux2, checksum
CMDC      = $0106
AUX1      = $0107
AUX2      = $0108
STAT0     = $010A        ; status byte 1: 0 bad command frame, 1 bad data frame, 2 operation failed
STAT1     = $010B        ; status byte 2: 1771 status from the last operation, as read
TRK       = $010C        ; target track
SEC       = $010D        ; target sector (1-18)
TXB       = $010E
RXEND     = $010F        ; receive: last buffer index + 1
TMO       = $0110        ; timeouts
RETRY     = $0111
MOTCNT    = $0112        ; idle half-seconds left before the motor stops
TMP       = $0113
FIDX      = $0114
NBAD      = $0115
LO        = $0116
HI        = $0117
TRKINV    = $0118
RESULT    = $0119        ; 0 = operation succeeded
VMODE     = $011A        ; read_sector: 0 = read into BUF, 1 = compare with BUF
DIFF      = $011B
TXCKS     = $011C
MOVED     = $011D
BADL      = $0130        ; bad sector list from format, 2 bytes each, up to 31 entries

        .org $0800

; ---- TIMED: receive a frame ---------------------------------------------------------------
; Receives bytes into $0080+ (index 1 goes to $0080) up to index RXEND-1, and returns C=0 when
; the frame is complete. rx_cmd takes a command frame and gives up (C=1) if COMMAND is
; released first; rx_data takes a data frame and gives up if COMMAND is asserted (the computer
; has moved on to a new command). The serial input is inverted on port B bit 7, so the bits
; are complemented after the frame.
;
; Bit sampling: the 9-cycle loop sees a start bit 0-8 cycles after its edge, and the first
; data bit is read 37 cycles after that: 37-45 cycles after the edge, mid-bit at 19040 baud
; (26.3 cycles per bit). Then one read every 26 cycles. This accepts bits of 92 to 97
; computer cycles (nominal 94, about 95 on a PAL machine). Both loops give up when COMMAND
; changes, so an abandoned frame never leaves the drive deaf.
rx_cmd:
        LDX #1
.wait:  BIT PB               ; 4  N = start bit, V = COMMAND
        BMI .start           ; 2/3
        BVS .wait            ; 3  loop while COMMAND is asserted
        SEC
        RTS
.start: LDY #8               ; 2
        NOP                  ; 20 cycles
        NOP
        NOP
        NOP
        NOP
        NOP
        NOP
        NOP
        NOP
        NOP
.bit:   NOP                  ; 8
        NOP
        NOP
        NOP
        LDA PB               ; 4  bit sampled on the last cycle
        ASL A                ; 2
        ROR !$007F,X         ; 7
        DEY                  ; 2
        BNE .bit             ; 3
        INX                  ; 2
        CPX RXEND            ; 4
        BNE .wait            ; 3  -> next byte's BIT 26 cycles after the last sample
        JMP rx_done

rx_data:
        LDX #1
.wait:  BIT PB               ; 4  N = start bit, V = COMMAND
        BMI .start           ; 2/3
        BVC .wait            ; 3  loop while COMMAND is released
        SEC
        RTS
.start: LDY #8               ; 2
        NOP                  ; 20 cycles
        NOP
        NOP
        NOP
        NOP
        NOP
        NOP
        NOP
        NOP
        NOP
.bit:   NOP                  ; 8
        NOP
        NOP
        NOP
        LDA PB               ; 4  bit sampled on the last cycle
        ASL A                ; 2
        ROR !$007F,X         ; 7
        DEY                  ; 2
        BNE .bit             ; 3
        INX                  ; 2
        CPX RXEND            ; 4
        BNE .wait            ; 3  -> next byte's BIT 26 cycles after the last sample
        JMP rx_done

rx_done:
        DEX
.inv:   LDA !$007F,X
        EOR #$FF
        STA !$007F,X
        DEX
        BNE .inv
        CLC
        RTS

; ---- TIMED: send one byte -------------------------------------------------------------------
; A = byte. Each bit is 26 cycles from one STA PB to the next. Keeps X.
txbyte:
        STA TXB              ; 4
        LDA PBSH0            ; 4
        STA PB               ; 4  start bit
        NOP                  ; 8
        NOP
        NOP
        NOP
        LDY #8               ; 2
.bit:   LSR TXB              ; 6
        LDA PBSH0            ; 4
        ADC #0               ; 2  DATA IN = the bit
        STA PB               ; 4
        NOP                  ; 2
        JMP .j               ; 3
.j:     DEY                  ; 2
        BNE .bit             ; 3
        NOP                  ; 9 cycles to make the last bit 26
        NOP
        NOP
        JMP .stop            ; 3
.stop:  LDA PBSH             ; 4
        STA PB               ; 4  stop bit
        RTS

; ---- send a frame -------------------------------------------------------------------------
; Sends Y bytes from BUF followed by their checksum.
txframe:
        STY TMP
        JSR cksum
        STA TXCKS
        LDX #0
.l:     LDA BUF,X
        JSR txbyte
        INX
        CPX TMP
        BNE .l
        LDA TXCKS
        JMP txbyte

; Checksum of Y bytes from BUF: the sum with every carry added back in.
cksum:
        LDX #0
        LDA #0
        CLC
.l:     ADC BUF,X
        INX
        DEY
        BNE .l
        ADC #0
        RTS

; ---- delays ---------------------------------------------------------------------------------
; Wait A milliseconds (1 to 255). Uses X and Y.
wait_ms:
        TAY
.o:     LDX #99
.i:     DEX
        BNE .i
        DEY
        BNE .o
        RTS

; Send one handshake byte (A) after a short turnaround.
handshake:
        PHA
        LDA #1
        JSR wait_ms
        PLA
        JMP txbyte

; ---- power-up -------------------------------------------------------------------------------
reset:
        SEI
        CLD
        LDX #$FF
        TXS
        LDA #MOTOR
        STA DDRA
        LDA #0
        STA PA                   ; motor off
        LDA #PB_OUT
        STA DDRB
        LDA #C_FORCE
        STA FDC_CMD
        STA TIM1                 ; no index pulse
        LDA #0
        STA STAT0
        STA STAT1
        STA MOTCNT
        ; Drive number from the two switches.
        LDA PA
        EOR #$FF
        AND #$05
        TAX
        LDA devtab,X
        STA DEVID
        ; Bring the head to track 0: step outward far enough from any position, ending on
        ; the coil pair that holds track 0. The carriage stop takes up the extra steps.
        LDA #43
        STA CURTRK
.home:  JSR coils
        LDA #6
        JSR wait_ms
        DEC CURTRK
        BPL .home
        LDA #0
        STA CURTRK
        JSR coils
        ; fall into the command loop

; ---- command loop ---------------------------------------------------------------------------
idle:
        LDA #245                 ; half-second ticks for the motor timeout
        STA TIM1024
.wait:  BIT PB
        BVS command
        BIT TFLAGS
        BPL .wait
        LDA #245
        STA TIM1024
        LDA MOTCNT
        BEQ .wait
        DEC MOTCNT
        BNE .wait
        LDA #0
        STA PA                   ; motor off
        JMP .wait

command:
        LDA #6
        STA RXEND
        JSR rx_cmd
        LDA #0
        ROL A
        STA RESULT               ; 1 = no complete frame
        ; wait for COMMAND to be released
        LDX #0
        LDY #20
.off:   BIT PB
        BVC .rel
        DEX
        BNE .off
        DEY
        BNE .off
        JMP idle
.rel:   LDA RESULT
        BNE idle
        LDA BUF
        CMP DEVID
        BNE idle                 ; not for this drive
        LDX #4
.cp:    LDA BUF,X
        STA CMDF,X
        DEX
        BPL .cp
        LDY #4
        JSR cksum
        CMP CMDF+4
        BNE nak_cmd
        LDA CMDC
        CMP #'S'
        BNE .n1
        JMP cmd_status
.n1:    CMP #'R'
        BNE .n2
        JMP cmd_read
.n2:    CMP #'W'
        BEQ .wr
        CMP #'P'
        BNE .n3
.wr:    JMP cmd_write
.n3:    CMP #'!'
        BNE nak_cmd
        JMP cmd_format

nak_cmd:
        LDA #1
        STA STAT0
        LDA #'N'
        JSR handshake
        JMP idle

; ---- status ---------------------------------------------------------------------------------
cmd_status:
        LDA #'A'
        JSR handshake
        LDA PA
        AND #MOTOR
        ASL A
        ASL A
        ASL A                    ; motor on -> bit 4
        ORA STAT0
        STA BUF
        LDA STAT1
        STA BUF+1
        LDA #$E0                 ; format timeout
        STA BUF+2
        LDA #0
        STA BUF+3
        LDA #'C'
        JSR handshake
        LDY #4
        JSR txframe
        JMP idle

; ---- read sector ----------------------------------------------------------------------------
cmd_read:
        JSR sector_ok
        BCS nak_cmd
        LDA #'A'
        JSR handshake
        LDA #0
        STA STAT0
        STA VMODE
        JSR motor_on
        JSR seek
        JSR read_sector
        LDA RESULT
        BEQ .ok
        LDA #4
        STA STAT0
        LDA #'E'
        BNE .send
.ok:    LDA #'C'
.send:  JSR handshake
        LDY #128
        JSR txframe
        JMP idle

; ---- write sector ('W' with verify, 'P' without) -------------------------------------------
cmd_write:
        JSR sector_ok
        BCS nak_cmd
        LDA #'A'
        JSR handshake
        LDA #0
        STA STAT0
        LDA #130                 ; 128 data bytes and the checksum
        STA RXEND
        JSR rx_data
        BCS .noframe
        LDY #128
        JSR cksum
        CMP RXCKS
        BNE .badframe
        LDA #'A'
        JSR handshake
        JSR motor_on
        JSR seek
        JSR write_sector
        LDA RESULT
        BNE .err
        LDA CMDC
        CMP #'W'
        BNE .ok
        LDA #1
        STA VMODE
        JSR read_sector
        LDA RESULT
        BNE .err
.ok:    LDA #'C'
        JSR handshake
        JMP idle
.err:   LDA #4
        STA STAT0
        LDA #'E'
        JSR handshake
        JMP idle
.badframe:
        LDA #2
        STA STAT0
        LDA #'N'
        JSR handshake
        JMP idle
.noframe:
        LDA #2
        STA STAT0
        JMP idle

; ---- format ---------------------------------------------------------------------------------
; Writes all 40 tracks, reads every sector back, and returns the list of sectors that failed
; (two bytes each, ended by $FFFF).
cmd_format:
        LDA #'A'
        JSR handshake
        LDA #0
        STA STAT0
        STA NBAD
        STA VMODE
        JSR motor_on
        LDA #0
        STA TRK
.ft:    JSR seek
        JSR format_track
        LDA RESULT
        BEQ .fnext
        LDA #4
        STA STAT0
        JSR fill_ff
        LDA #'E'
        JMP .reply
.fnext: INC TRK
        LDA TRK
        CMP #40
        BNE .ft
        ; verify, in the order the sectors pass under the head
        LDA #0
        STA TRK
.vt:    JSR seek
        LDA #0
        STA FIDX
.vs:    LDY FIDX
        LDA ilv,Y
        STA SEC
        JSR read_sector
        LDA RESULT
        BEQ .vok
        JSR add_bad
.vok:   INC FIDX
        LDA FIDX
        CMP #18
        BNE .vs
        INC TRK
        LDA TRK
        CMP #40
        BNE .vt
        ; reply: the bad sector list, $FFFF, then zeros to the end of the frame
        LDX #127
        LDA #0
.z:     STA BUF,X
        DEX
        BPL .z
        LDA NBAD
        ASL A
        TAX
        LDA #$FF
        STA BUF,X
        STA BUF+1,X
        TXA
        BEQ .clean
.cp:    DEX
        LDA BADL,X
        STA BUF,X
        TXA
        BNE .cp
        LDA #4
        STA STAT0
        LDA #'E'
        BNE .reply
.clean: LDA #'C'
.reply: JSR handshake
        LDY #128
        JSR txframe
        JMP idle

fill_ff:
        LDX #127
        LDA #$FF
.f:     STA BUF,X
        DEX
        BPL .f
        RTS

; Record TRK*18+SEC as a bad sector.
add_bad:
        LDA NBAD
        CMP #31
        BCS .full
        LDA SEC
        STA LO
        LDA #0
        STA HI
        LDX TRK
.m:     BEQ .put
        LDA LO
        CLC
        ADC #18
        STA LO
        LDA HI
        ADC #0
        STA HI
        DEX
        JMP .m
.put:   LDA NBAD
        ASL A
        TAX
        LDA LO
        STA BADL,X
        LDA HI
        STA BADL+1,X
        INC NBAD
.full:  RTS

; ---- sector number ----------------------------------------------------------------------------
; AUX1/AUX2 to TRK and SEC. C=1 when the sector is outside 1-720.
sector_ok:
        LDA AUX1
        SEC
        SBC #1
        STA LO
        LDA AUX2
        SBC #0
        STA HI
        BCC .bad                 ; sector 0
        CMP #2
        BCC .ok
        BNE .bad
        LDA LO
        CMP #$D0                 ; 720
        BCS .bad
.ok:    LDX #0
.div:   LDA LO
        SEC
        SBC #18
        TAY
        LDA HI
        SBC #0
        BCC .done
        STA HI
        STY LO
        INX
        JMP .div
.done:  STX TRK
        LDY LO
        INY
        STY SEC
        CLC
        RTS
.bad:   SEC
        RTS

; ---- mechanism ------------------------------------------------------------------------------
; Energize the coil pair for the position in CURTRK.
coils:
        LDA CURTRK
        AND #3
        TAX
        LDA coiltab,X
        STA PBSH0
        ORA #1
        STA PBSH
        STA PB
        RTS

; Step to TRK, 6 ms a step, and let the head settle.
seek:
        LDA #0
        STA MOVED
.loop:  LDA CURTRK
        CMP TRK
        BEQ .done
        BCC .in
        DEC CURTRK
        JMP .move
.in:    INC CURTRK
.move:  JSR coils
        LDA #6
        JSR wait_ms
        LDA #1
        STA MOVED
        JMP .loop
.done:  LDA MOVED
        BEQ .r
        LDA #10
        JSR wait_ms
.r:     RTS

; Start the spindle if it is stopped and give it time to reach speed.
motor_on:
        LDA #6                   ; stop after 3 idle seconds
        STA MOTCNT
        LDA PA
        AND #MOTOR
        BNE .r
        LDA #MOTOR
        STA PA
        LDX #4                   ; one second to come up to speed
.spin:  TXA
        PHA
        LDA #250
        JSR wait_ms
        PLA
        TAX
        DEX
        BNE .spin
.r:     RTS

; ---- 1771: read or verify a sector ------------------------------------------------------------
; Reads TRK/SEC into BUF (VMODE 0) or compares it with BUF (VMODE 1). Up to four tries.
; RESULT = 0 on success. STAT1 = the 1771 status as read.
read_sector:
        LDA #4
        STA RETRY
.try:   LDA TRK
        EOR #$FF
        STA FDC_TRK
        LDA SEC
        EOR #$FF
        STA FDC_SEC
        LDA #0
        STA DIFF
        LDA #C_READ
        STA FDC_CMD
        LDA #80                  ; about 2.5 revolutions for the sector to come round
        STA TMO
        LDX #0
.w1:    BIT PA                   ; N = DRQ, V = INTRQ
        BMI .data
        BVS .end
        DEX
        BNE .w1
        DEC TMO
        BNE .w1
        LDA #C_FORCE
        STA FDC_CMD
        JMP .fail
.data:  LDX #0
        LDA VMODE
        BNE .cmp
.rd:    LDA FDC_DATA             ; 18 cycles a byte
        STA BUF,X
        INX
        BMI .tail
.w2:    BIT PA
        BMI .rd
        BVC .w2
        JMP .end
.cmp:   LDA FDC_DATA             ; 26 cycles a byte
        EOR BUF,X
        ORA DIFF
        STA DIFF
        INX
        BMI .tail
.w3:    BIT PA
        BMI .cmp
        BVC .w3
        JMP .end
.tail:  LDX #0
.w4:    BIT PA
        BVS .end
        DEX
        BNE .w4
        LDA #C_FORCE
        STA FDC_CMD
.end:   LDA FDC_CMD              ; status; clears INTRQ
        STA STAT1
        AND #S_RNF+S_CRC+S_LOST
        CMP #S_RNF+S_CRC+S_LOST
        BNE .fail
        LDA DIFF
        BNE .fail
        LDA #0
        STA RESULT
        RTS
.fail:  DEC RETRY
        BEQ .out
        JMP .try
.out:   LDA #1
        STA RESULT
        RTS

; ---- 1771: write a sector -------------------------------------------------------------------
write_sector:
        LDA #2
        STA RETRY
.try:   LDA TRK
        EOR #$FF
        STA FDC_TRK
        LDA SEC
        EOR #$FF
        STA FDC_SEC
        LDA #C_WRITE
        STA FDC_CMD
        LDA #80
        STA TMO
        LDX #0
.w1:    BIT PA
        BMI .data
        BVS .end                 ; refused at once: write protected
        DEX
        BNE .w1
        DEC TMO
        BNE .w1
        LDA #C_FORCE
        STA FDC_CMD
        JMP .fail
.data:  LDX #0
.wr:    LDA BUF,X
        STA FDC_DATA
        INX
        BMI .tail
.w2:    BIT PA
        BMI .wr
        BVC .w2
        JMP .end
.tail:  LDX #0
.w3:    BIT PA
        BVS .end
        DEX
        BNE .w3
        LDA #C_FORCE
        STA FDC_CMD
.end:   LDA FDC_CMD
        STA STAT1
        AND #S_WPROT+S_RNF+S_LOST
        CMP #S_WPROT+S_RNF+S_LOST
        BNE .fail
        LDA #0
        STA RESULT
        RTS
.fail:  LDA STAT1
        AND #S_WPROT
        BEQ .give_up             ; write protected: no retry
        DEC RETRY
        BNE .try
.give_up:
        LDA #1
        STA RESULT
        RTS

; ---- 1771: format a track ---------------------------------------------------------------------
; Write Track starts at an index pulse and runs to the next one. The 6532 timer makes both:
; a short count to start, then one revolution (102 x 1024 cycles, a little over the 208.3 ms
; turn, so the closing fill runs over the start of the track's own leading zeros).
;
; Track layout, as the original drive lays it down (media values; the CPU writes their
; complements because the 1771 data bus is inverted):
;   6 x 00, FC (index mark), 16 x 00, then for each sector in the order of ilv:
;   FE, track, 00, sector, 00, F7 (2 CRC bytes), 17 x 00, FB, 128 x FF (reads as 00 on the
;   computer), F7, and between sectors 9 x 00, 3 x FF, 6 x 00; then 00 to the next index.
; Each byte must be loaded within 32 cycles of DRQ; single-byte runs take 28 or fewer.
format_track:
        LDA TRK
        EOR #$FF
        STA TRKINV
        LDA #C_WTRACK
        STA FDC_CMD
        LDX #0
.w0:    BIT PA
        BMI .first
        BVS .ab0                 ; write protected
        DEX
        BNE .w0
.ab0:   JMP .abort
.first: LDA #$FF                 ; leading 00
        STA FDC_DATA
        LDA #8
        STA TIM1I                ; index pulse: the write starts
        LDA #$FF
.w1:    BIT PA
        BMI .s1
        BVC .w1
        JMP .abort
.s1:    STA FDC_DATA
        LDA #102
        STA TIM1024I             ; end the pulse; the next one closes the track
        LDA #$FF                  ; rest of the 6 x 00
        LDX #4
.a1:   BIT PA
        BMI .b1
        BVC .a1
        JMP .abort
.b1:   STA FDC_DATA
        DEX
        BNE .a1
        LDA #$03                  ; FC: index address mark
.a2:   BIT PA
        BMI .b2
        BVC .a2
        JMP .abort
.b2:   STA FDC_DATA
        LDA #$FF                  ; 16 x 00
        LDX #16
.a3:   BIT PA
        BMI .b3
        BVC .a3
        JMP .abort
.b3:   STA FDC_DATA
        DEX
        BNE .a3
        LDY #0
.sector:
        LDA #$01                  ; FE: ID address mark
.a4:   BIT PA
        BMI .b4
        BVC .a4
        JMP .abort
.b4:   STA FDC_DATA
        LDA TRKINV                ; track
.a5:   BIT PA
        BMI .b5
        BVC .a5
        JMP .abort
.b5:   STA FDC_DATA
        LDA #$FF                  ; 00
.a6:   BIT PA
        BMI .b6
        BVC .a6
        JMP .abort
.b6:   STA FDC_DATA
        LDA ilvinv,Y              ; sector
.a7:   BIT PA
        BMI .b7
        BVC .a7
        JMP .abort
.b7:   STA FDC_DATA
        LDA #$FF                  ; 00: 128-byte sectors
.a8:   BIT PA
        BMI .b8
        BVC .a8
        JMP .abort
.b8:   STA FDC_DATA
        LDA #$08                  ; F7: the two CRC bytes
.a9:   BIT PA
        BMI .b9
        BVC .a9
        JMP .abort
.b9:   STA FDC_DATA
        LDA #$FF                  ; 17 x 00
        LDX #17
.a10:   BIT PA
        BMI .b10
        BVC .a10
        JMP .abort
.b10:   STA FDC_DATA
        DEX
        BNE .a10
        LDA #$04                  ; FB: data address mark
.a11:   BIT PA
        BMI .b11
        BVC .a11
        JMP .abort
.b11:   STA FDC_DATA
        LDA #$00                  ; 128 x FF
        LDX #128
.a12:   BIT PA
        BMI .b12
        BVC .a12
        JMP .abort
.b12:   STA FDC_DATA
        DEX
        BNE .a12
        LDA #$08                  ; F7: CRC
.a13:   BIT PA
        BMI .b13
        BVC .a13
        JMP .abort
.b13:   STA FDC_DATA
        INY
        CPY #18
        BEQ .fill
        LDA #$FF                  ; 9 x 00
        LDX #9
.a14:   BIT PA
        BMI .b14
        BVC .a14
        JMP .abort
.b14:   STA FDC_DATA
        DEX
        BNE .a14
        LDA #$00                  ; 3 x FF
        LDX #3
.a15:   BIT PA
        BMI .b15
        BVC .a15
        JMP .abort
.b15:   STA FDC_DATA
        DEX
        BNE .a15
        LDA #$FF                  ; 6 x 00
        LDX #6
.a16:   BIT PA
        BMI .b16
        BVC .a16
        JMP .abort
.b16:   STA FDC_DATA
        DEX
        BNE .a16
        JMP .sector
.fill:  LDA #$FF                 ; 00 to the end of the revolution
.f:     BIT PA
        BVS .end
        BPL .f
        STA FDC_DATA
        JMP .f
.end:   LDA FDC_CMD
        STA STAT1
        STA TIM1                 ; timer off: no more index pulses
        LDA STAT1
        AND #S_WPROT+S_LOST
        CMP #S_WPROT+S_LOST
        BNE .bad
        LDA #0
        STA RESULT
        RTS
.abort: LDA #C_FORCE
        STA FDC_CMD
        STA TIM1
        LDA FDC_CMD
        STA STAT1
.bad:   LDA #1
        STA RESULT
        RTS

; ---- tables ---------------------------------------------------------------------------------
devtab:  .byte $31, $32, $00, $00, $34, $33      ; by switches closed: none, B, -, -, A, A+B
coiltab: .byte $24, $0C, $18, $30                ; coil pair (PB2-5) for track position & 3
; Physical sector order around a track (each sector 7 after the last), as the original
; drive formats it.
ilv:     .byte 18, 7, 14, 3, 10, 17, 6, 13, 2, 9, 16, 5, 12, 1, 8, 15, 4, 11
ilvinv:  .byte 18^$FF, 7^$FF, 14^$FF, 3^$FF, 10^$FF, 17^$FF, 6^$FF, 13^$FF, 2^$FF
         .byte 9^$FF, 16^$FF, 5^$FF, 12^$FF, 1^$FF, 8^$FF, 15^$FF, 4^$FF, 11^$FF

        .org $0FFA
        .word reset, reset, reset
