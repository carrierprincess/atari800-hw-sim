; Operating system locations used by BASIC.

warmst  = $08           ;0 at power-on, $FF after SYSTEM RESET
dosvec  = $0A
pokmsk  = $10
brkkey  = $11           ;0 while BREAK has been pressed
rtclok  = $12
appmhi  = $0E           ;highest address the program has claimed
lmargn  = $52
rowcrs  = $54
colcrs  = $55
ramtop  = $6A
fr0     = $D4           ;floating point register 0 (6 bytes)
fr1     = $E0
cix     = $F2
inbuff  = $F3
flptr   = $FC
memtop_os = $02E5
memlo   = $02E7
iocb    = $0340
iccom   = $0342
icsta   = $0343
icbal   = $0344
icbah   = $0345
icbll   = $0348
icblh   = $0349
icax1   = $034A
icax2   = $034B
lbuff   = $0580         ;line buffer
ciov    = $E456
afp     = $D800         ;ASCII at (inbuff),cix to FR0; carry set if not a number
ifp     = $D9AA         ;16 bit integer in FR0 to floating point
zfr0    = $DA44         ;FR0 = 0
fsub    = $DA60         ;FR0 = FR0 - FR1; carry set on overflow
fadd    = $DA66         ;FR0 = FR0 + FR1
fmul    = $DADB         ;FR0 = FR0 * FR1
fdiv    = $DB28         ;FR0 = FR0 / FR1
fasc    = $D8E6         ;FR0 to ASCII at (inbuff); the last character has its top bit set
fpi     = $D9D2         ;FR0 to a 16 bit integer in FR0; carry set if out of range

; CIO commands
CIO_OPEN    = $03
CIO_GETREC  = $05
CIO_GETCHR  = $07
CIO_PUTREC  = $09
CIO_PUTCHR  = $0B
CIO_CLOSE   = $0C

EOL     = $9B
