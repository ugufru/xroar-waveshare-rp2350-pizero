\ zcheck.fs: PIZERO-400. zero.fs's words, and what came of them as lines in
\ the board's serial log. It does not return to BASIC.
INCLUDE ../../../coco/lib/zero.fs

DATA[PY line
bytes(16)
]DATA
VARIABLE _at
$6000 CONSTANT buf

: digit  ( n -- )  $F AND  DUP 9 > IF 7 + THEN  $30 +  _at @ C!  1 _at +! ;
: hex4   ( n -- )  DUP 12 RSHIFT digit  DUP 8 RSHIFT digit  DUP 4 RSHIFT digit  digit ;
: say2   ( a b -- )  line _at !  SWAP hex4 hex4  line 8 z-log ;
: names  ( -- )  buf BEGIN DUP C@ IF DUP z-leaf z-log z-next 0 ELSE -1 THEN UNTIL DROP ;

: check  ( -- )
  z-find 0= IF EXIT THEN
  $11 z-ask 5 z-ask say2
  buf $43 z-block  buf 2 + C@ say2
  S" /COCO/BACH/BRAND3C.MID" buf 100 z-stat DROP  z-wait z-len say2  buf z-leaf z-log
  S" /COCO/BACH/*.MID" buf 100 z-list DROP
  BEGIN z-wait DUP z-len say2  names  8 = IF z-more DROP 0 ELSE -1 THEN UNTIL
  S" /COCO/BACH/NOPE.MID" buf 100 z-load DROP  z-wait z-len say2
  S" /COCO/BACH/BRAND3C.MID" $0600 0 z-loadp  S" X" buf 1 z-stat say2
  z-wait z-len say2 ;

check
S" END" z-log
BEGIN AGAIN
