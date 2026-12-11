; Token values, the same as Atari BASIC's.

TOK_EOS     = $14       ;end of statement (:)
TOK_EOL     = $16       ;end of line
DIRECT_LINE = $8000     ;line number of the direct mode line, always last in the program

TOK_ILET    = $36       ;assignment without LET
TOK_ERROR   = $37       ;a line that failed syntax, kept as text

TOK_CNUM    = $0E       ;number constant, 6 bytes follow
TOK_CSTR    = $0F       ;string constant, length and characters follow
TOK_COMMA   = $12
TOK_SEMI    = $15
TOK_GOTO_ON = $17
TOK_GOSUB_ON= $18
TOK_TO      = $19
TOK_STEP    = $1A
TOK_THEN    = $1B
TOK_HASH    = $1C
TOK_LE      = $1D
TOK_NE      = $1E
TOK_GE      = $1F
TOK_LT      = $20
TOK_GT      = $21
TOK_EQ      = $22
TOK_POWER   = $23
TOK_MUL     = $24
TOK_ADD     = $25
TOK_SUB     = $26
TOK_DIV     = $27
TOK_NOT     = $28
TOK_OR      = $29
TOK_AND     = $2A
TOK_LPAREN  = $2B
TOK_RPAREN  = $2C
TOK_LETNUM  = $2D       ;= assigning a number
TOK_LETSTR  = $2E       ;= assigning a string
TOK_SLE     = $2F       ;string comparisons, same order as the numeric ones
TOK_UPLUS   = $35
TOK_UMINUS  = $36
TOK_SUBSTR  = $37       ;( after a string variable
TOK_ARRAY   = $38       ;( after an array variable
TOK_DIMARR  = $39       ;the same two inside DIM
TOK_FUNC    = $3A       ;( after a function name
TOK_DIMSTR  = $3B
TOK_SUBCOMMA= $3C       ;comma between subscripts
