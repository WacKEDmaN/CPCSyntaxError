10 ' The V9990 itself (no coprocessor): registers, palette, VRAM, its LMMV and LINE commands
20 MODE 1:PRINT "V9990 HARDWARE":PRINT
30 PRINT "Mode B1 with a 64-colour palette,"
40 PRINT "VRAM written byte by byte, then the"
50 PRINT "V9990's own LMMV and LINE commands.":PRINT:PRINT "Press a key":|WAITKEY
60 |GFX:|GFX,0
70 ' B1, 8 bits a dot, the palette's colours (R#13 PLTM 0), 512K, no interrupts; then the display on
80 |VREG,6,&82,0:|VREG,9,0:|VREG,13,0:|VREG,15,0,0:|VREG,8,&82
90 ' the palette: 64 entries, red green blue 0-31
110 FOR I=0 TO 63:H=I MOD 32:IF I=0 THEN R=0:G=0:B=0 ELSE IF I<32 THEN R=31-H:G=H:B=0 ELSE R=0:G=31-H:B=H
120 |VPAL,I,R,G,B:NEXT
125 ' clear: LMMV (R#36-49, then the command R#52 = &20) over the whole 256 x 212 with colour 0
126 |VREG,36,0,0,0,0,0,1,212,0,0,12,255,255,0,0:|VREG,52,&20
130 ' its memory a byte at a time: the top 2 lines
150 FOR I=0 TO 511:|VPOKE,0,I,(I\4) AND 63:NEXT
160 ' LMMV: 16 bars
170 FOR I=0 TO 15:X=I*16:C=I*4+3:GOSUB 800:NEXT
180 ' LINE: a star of 48 lines
190 FOR A=0 TO 47:EX=INT(90*COS(A*PI/24)):EY=INT(70*SIN(A*PI/24)):C=A+8:GOSUB 850:NEXT
200 |WAITKEY:|GFX,0:CLEAR:RUN"DISC"
800 ' LMMV: 16x100 dots at (X,40), colour C
810 |VREG,36,X,0,40,0,16,0,100,0,0,12,255,255,C,C:|VREG,52,&20:RETURN
850 ' LINE from (128,140) by (EX,EY), colour C
860 MJ=ABS(EX):MI=ABS(EY):G=0:IF MI>MJ THEN G=1:T=MJ:MJ=MI:MI=T
870 IF EX<0 THEN G=G+4
880 IF EY<0 THEN G=G+8
890 |VREG,36,128,0,140,0,MJ,0,MI,0,G,12,255,255,C,C:|VREG,52,&B0:RETURN
