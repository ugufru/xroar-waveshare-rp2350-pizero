* zcheck.asm: PIZERO-400. Every call in ~/github/coco/lib/zero.asm, and what came of it as
* lines in the board's serial log. Runs on a CoCo 2 too. From BASIC:
* CLEAR 200,&H3FFF:LOADM"ZCHECK":EXEC
        ORG     $4000
START   PSHS    CC,DP
        CLRA
        TFR     A,DP
        JSR     ZFIND
        LBNE    OUT
        LDU     #QS             the questions
Q1      LDA     ,U+
        BEQ     Q2
        PSHS    A
        JSR     ZASK
        PULS    A
        PSHS    B
        LDX     #LINE
        JSR     HEX             the question
        LDA     #'=
        STA     ,X+
        PULS    A
        JSR     HEX             its answer
        JSR     SAY
        BRA     Q1
Q2      LDA     #$05            one that is not there: 1
        JSR     ZASK
        LDX     #LINE
        JSR     HEX
        JSR     SAY
        LDB     #$40            CHART, all 32 bytes
        LDA     #32
        JSR     BLOCK
        LDB     #$41            PROFILE, the first 52
        LDA     #52
        JSR     BLOCK
        LDB     #$43            TIME
        LDA     #7
        JSR     BLOCK
        LDB     #$42            REPORT: how much
        LDY     #BUF
        JSR     ZBLOCK
        JSR     RESULT
        LDX     #SONG           STAT
        LDY     #BUF
        LDD     #200
        JSR     ZSTAT
        JSR     RESULT
        LDX     #BUF+10
        JSR     ZLOG
        LDX     #SONGS          LIST, in small parts
        LDY     #BUF
        LDD     #100
        JSR     ZLIST
L1      JSR     RESULT
        LDX     #BUF
        TST     ,X
        BEQ     L3
L2      PSHS    X
        LEAX    10,X
        JSR     ZLOG
        PULS    X
        JSR     ZNEXT
        BNE     L2
L3      LDA     LAST
        CMPA    #8
        BNE     L4
        JSR     ZMORE
        BRA     L1
L4      LDX     #SONG           LOAD, the first 8K, on any machine
        LDY     #BUF
        LDD     #$2000
        JSR     ZLOAD
        JSR     SUMS
        LDX     #NOPE           a file that is not there: 5
        LDY     #BUF
        LDD     #$2000
        JSR     ZLOAD
        JSR     RESULT
        LDX     #SONG           into ROM: 3
        LDY     #$FF00
        LDD     #$0040
        JSR     ZLOAD
        JSR     RESULT
        LDX     #SONG           a second one meanwhile: 4, and then STOP: 9
        LDY     #BUF
        LDD     #$2000
        JSR     ZLOAD
        LDX     #SONG
        LDY     #BUF
        LDD     #$2000
        JSR     ZSTAT
        STA     LAST
        JSR     ZSTOP
        JSR     ZWAIT
        PSHS    A
        LDX     #LINE
        LDA     LAST
        JSR     HEX
        PULS    A
        JSR     HEX
        JSR     SAY
        LDA     #$11            RAM: a CoCo 3 has 8
        JSR     ZASK
        CMPB    #8
        BNE     OUT
        LDX     #SONG           all of it, to physical $60000
        LDY     #$0600
        LDD     #0
        JSR     ZLOADP
        JSR     RESULT
OUT     PULS    CC,DP,PC

* BLOCK: B = the command, A = how many bytes of it to show.
BLOCK   PSHS    A
        LDY     #BUF
        JSR     ZBLOCK
        STA     LAST
        LDX     #LINE
        JSR     HEX
        LDA     #32
        STA     ,X+
        LDU     #BUF
B1      LDA     ,U+
        JSR     HEX
        DEC     ,S
        BNE     B1
        LEAS    1,S
        BRA     SAY

* RESULT: wait, then "result bytes".
RESULT  JSR     ZWAIT
        STA     LAST
        LDX     #LINE
        JSR     HEX
        LDA     #32
        STA     ,X+
        LDU     #ZGOT
        JSR     HEX2
        LDA     ,U
        JSR     HEX
SAY     CLR     ,X
        LDX     #LINE
        JMP     ZLOG

* SUMS: RESULT, then the sum of the bytes at BUF, and the sum of the sums.
SUMS    JSR     ZWAIT
        STA     LAST
        LDY     ZGOT+1
        LDX     #BUF
        LDD     #0
        STD     S1
        STD     S2
U1      LDB     ,X+
        CLRA
        ADDD    S1
        STD     S1
        ADDD    S2
        STD     S2
        LEAY    -1,Y
        BNE     U1
        LDX     #LINE
        LDA     LAST
        JSR     HEX
        LDA     #32
        STA     ,X+
        LDU     #S1
        JSR     HEX2
        JSR     HEX2
        BRA     SAY

HEX2    LDA     ,U+
        BSR     HEX
        LDA     ,U+
HEX     PSHS    A
        LSRA
        LSRA
        LSRA
        LSRA
        BSR     DIGIT
        PULS    A
        ANDA    #15
DIGIT   ADDA    #'0
        CMPA    #'9
        BLS     D1
        ADDA    #7
D1      STA     ,X+
        RTS

QS      FCB     $01,$10,$11,$20,$21,$22,$23,$31,$32,0
SONG    FCC     "/COCO/BACH/BRAND3C.MID"
        FCB     0
SONGS   FCC     "/COCO/BACH/*.MID"
        FCB     0
NOPE    FCC     "/COCO/BACH/NOPE.MID"
        FCB     0
LAST    FCB     0
S1      FDB     0
S2      FDB     0
        INCLUDE ../../../coco/lib/zero.asm
LINE    RMB     128
BUF     EQU     $5000           8K, to $6FFF
        END     START
