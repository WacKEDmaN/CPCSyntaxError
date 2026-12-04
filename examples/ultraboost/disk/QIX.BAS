10 ' Demo: bouncing lines on the CPC's own screen, flicker-free with |CSHOW,1
20 MODE 1:INK 0,0:INK 1,26:INK 2,6:INK 3,18:BORDER 0
30 PRINT "LINES":PRINT:PRINT "Drawn by the coprocessor into card"
40 PRINT "ROM 13. |CSHOW,1 copies only the bytes"
50 PRINT "that changed into the hidden screen,"
60 PRINT "then shows it in the flyback: no"
70 PRINT "flicker.  Any key stops it.":FOR I=1 TO 2000:NEXT
80 MEMORY &3FFF:DEFINT A-Z:MODE 1:N=16:DIM A(16),B(16),C(16),D(16):|CANVAS,13:|CCLS
90 X=50:Y=20:Z=250:W=150:U=5:V=3:S=-4:T=6:H=0:K=0
100 X=X+U:IF X<0 OR X>319 THEN U=-U:X=X+2*U
110 Y=Y+V:IF Y<0 OR Y>199 THEN V=-V:Y=Y+2*V
120 Z=Z+S:IF Z<0 OR Z>319 THEN S=-S:Z=Z+2*S
130 W=W+T:IF W<0 OR W>199 THEN T=-T:W=W+2*T
140 |CLINE,A(H),B(H),C(H),D(H),0
150 A(H)=X:B(H)=Y:C(H)=Z:D(H)=W:|CLINE,X,Y,Z,W,1+(K\8) MOD 3
160 H=(H+1) MOD N:K=(K+1) AND 255:|CSHOW,1
170 IF INKEY$="" THEN 100
180 MODE 1:INK 0,1:INK 1,24:BORDER 1:CLEAR:RUN"DISC"
