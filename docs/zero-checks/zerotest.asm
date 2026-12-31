* zerotest.asm: PIZERO-396 to 399. Give the Zero port one LOAD or LIST and
* report what came, through the port's own LOG, to the board's serial log.
* The name is at NAME, the command at CMD: zerotest.bas pokes them.
* A LOAD goes to physical $60000 (a CoCo 3's blocks $30 up) and its bytes
* are summed there: s1 is the sum, s2 the sum of the sums, both 16 bits.
        ORG     $6000
REQ     FCB     24,1            the request: 24 bytes, a physical address
        FDB     NAME,0
        FCB     $06,0,0         buffer $60000
        FCB     $00,$FF,$FF     as much as 65,535 bytes
        FDB     0,0             from the start
        RMB     8
CMD     FCB     $90
S1      FDB     0
S2      FDB     0
START   LDD     $FF66
        CMPD    #$5A52          "ZR"
        LBNE    NONE
        CLR     REQ+20
        CLR     REQ+21
        CLR     REQ+22
        CLR     REQ+23
        LDX     #REQ
        STX     $FF66
        LDA     CMD
        STA     $FF64
        LDA     $FF64
        BMI     WAIT
        STA     REQ+19          refused: say why
        BRA     SAY
WAIT    LDA     REQ+19
        BMI     WAIT
SAY     LDD     #0
        STD     S1
        STD     S2
        LDY     REQ+17          how many came
        BEQ     SHOW
        ORCC    #$50
        LDA     #$30
BLOCK   STA     $FFA4           8K at a time at $8000
        PSHS    A
        LDX     #$8000
BYTE    LDB     ,X+
        CLRA
        ADDD    S1
        STD     S1
        ADDD    S2
        STD     S2
        LEAY    -1,Y
        BEQ     LAST
        CMPX    #$A000
        BNE     BYTE
        PULS    A
        INCA
        BRA     BLOCK
LAST    PULS    A
        LDA     #$3C            BASIC's own block back
        STA     $FFA4
        ANDCC   #$AF
SHOW    LDX     #TEXT
        LDU     #REQ+16
        LDA     REQ+19
        BSR     HEX
        LEAX    1,X
        LDB     #3
CNT     LDA     ,U+
        BSR     HEX
        DECB
        BNE     CNT
        LEAX    1,X
        LDU     #S1
        LDB     #4
SUMS    LDA     ,U+
        BSR     HEX
        DECB
        BNE     SUMS
        LDX     #LREQ
        STX     $FF66
        LDA     #$83            LOG
        STA     $FF64
NONE    RTS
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
        BLS     PUT
        ADDA    #7
PUT     STA     ,X+
        RTS
LREQ    FCB     24,0
        FDB     TEXT
        RMB     20
TEXT    FCC     "RR CCCCCC SSSSSSSS"
        FCB     0
        ORG     $6120
NAME    FCB     0
        END     START
