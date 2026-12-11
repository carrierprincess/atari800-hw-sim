; BASIC's page zero. $80-$91 are the documented pointers every Atari BASIC program may PEEK;
; they must be at these addresses and mean the same thing.

lomem   = $80           ;start of BASIC's memory: a 256 byte buffer used while tokenizing
vntp    = $82           ;variable name table
vntd    = $84           ;end of the variable name table (its zero byte)
vvtp    = $86           ;variable value table, 8 bytes per variable
stmtab  = $88           ;the program, lines in ascending order
stmcur  = $8A           ;the line being executed
starp   = $8C           ;strings and arrays
runstk  = $8E           ;FOR/GOSUB stack
memtop  = $90           ;end of BASIC's memory in use

; working storage (not part of the documented interface)
ptr1    = $92
ptr2    = $94
ptr3    = $96
tmp1    = $98
tmp2    = $99
cox     = $9A           ;tokenizer: next free byte of the output buffer
stmbeg  = $9B           ;tokenizer: where the current statement's offset byte is
cixsave = $9C           ;tokenizer: input position at the start of the statement
coxsave = $9D           ;tokenizer: output position at the start of the statement
errpos  = $9E           ;tokenizer: furthest input position any attempt reached
sidx    = $9F           ;tokenizer: statement table entry being tried
linenum = $A0           ;line number of the line being entered (2 bytes)
spsave  = $A2           ;stack pointer to return to when a statement's syntax fails
nstart  = $A3           ;start of a name in the line buffer
nlen    = $A4           ;its length, type suffix included
vtype   = $A5           ;$00 number, $40 array, $80 string
varnum  = $A6
nameptr = $A8           ;entry of the statement name table being tried (2 bytes)
optype  = $AA           ;type of the operand just parsed: $00 number, $80 string
dimmode = $AB           ;nonzero while parsing DIM, where ( takes the DIM tokens
count   = $AC
cixline = $AD           ;tokenizer: input position of the first statement
mustnum = $AE           ;tokenizer: the expression being parsed has to be a number

exidx   = $AF           ;executor: position in the current line
nxtstmt = $B0           ;executor: position of the next statement in the line
linelen = $B1           ;executor: length of the current line
lptr    = $B2           ;LIST: the line being listed (2 bytes)
lend    = $B4           ;LIST: where the statement being listed ends

argsp   = $B5           ;evaluator: top of the argument stack (offset in the lomem page)
opsp    = $B9           ;evaluator: top of the operator stack (same page, growing down)
psep    = $BE           ;PRINT: the last thing printed was a separator
pcol    = $BF           ;PRINT: characters printed since the start of the line
optok   = $C0           ;evaluator: operator being executed
etmp    = $C1           ;evaluator scratch (2 bytes)

; locations Atari BASIC programs PEEK and POKE; reserved for the same uses
stopln  = $BA           ;line where STOP, BREAK or an error happened
trapln  = $BC           ;TRAP line
errsav  = $C3           ;last error number
ptabw   = $C9           ;PRINT tab width
loadflg = $CA           ;nonzero while LOAD is rewriting memory
