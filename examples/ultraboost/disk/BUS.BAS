10 ' Demo: the card stops the Z80 for a moment at a time and works on the CPC's memory itself. 12 whole screens are kept on the card, then shown as a film
20 MODE 1:INK 0,0:INK 1,24:INK 2,6:INK 3,20:BORDER 0:PEN 1:PRINT "THE CARD ON THE CPC'S BUS":PRINT
30 MEMORY &3FFF:DEFINT A-Z:R=0:|BUS,@R:IF R<1 THEN PRINT "No answer from the CPC's bus. This needs":PRINT "the level shifter's wires (README).":PRINT:PRINT "Press a key for the menu":|WAITKEY:GOTO 200
40 PRINT "This CPC has";R*64;"K.":PRINT:PRINT "16K of its memory, BASIC's time included:"
50 T!=TIME:FOR I=1 TO 10:|BFILL,&4000,&4000,0:NEXT:PRINT "  filled";:GOSUB 300
60 T!=TIME:FOR I=1 TO 10:|BGET,0,&4000,&4000:NEXT:PRINT "  read  ";:GOSUB 300
70 T!=TIME:FOR I=1 TO 10:|BPUT,0,&4000,&4000:NEXT:PRINT "  put   ";:GOSUB 300
80 PRINT:PRINT "Now 12 screens are drawn and kept in the":PRINT "card's memory...":|CANVAS,13:DEG
90 FOR F=0 TO 11:|CCLS:FOR K=0 TO 17:A!=K*20+F*20/12:X=160+159*COS(A!):Y=100+99*SIN(A!):|CLINE,160,100,X,Y,1+K MOD 3:NEXT
100 FOR K=0 TO 5:W=8+K*30+F*2.5:|CLINE,160-W,100,160,100-W*0.6,3:|CLINE,160,100-W*0.6,160+W,100,3:|CLINE,160+W,100,160,100+W*0.6,3:|CLINE,160,100+W*0.6,160-W,100,3:NEXT
110 |BPUT,255,&C000,&4000:|BGET,F,&C000,&4000:NEXT
120 ' the film: each screen into the hidden 16K, then shown from the flyback
130 F=0:N=0:P=&4000:T!=TIME
140 |BPUT,F,P,&4000:CALL &BD19:OUT &BC00,12:IF P=&4000 THEN OUT &BD00,&10:P=&C000 ELSE OUT &BD00,&30:P=&4000
150 N=N+1:F=(F+1) MOD 12:IF INKEY$="" THEN 140
160 T!=(TIME-T!)/300:OUT &BC00,12:OUT &BD00,&30
170 MODE 1:PRINT USING "##.# whole screens a second";N/T!:PRINT:PRINT "Press a key for the menu":|WAITKEY
200 INK 0,1:INK 1,24:INK 2,20:INK 3,6:BORDER 1:MODE 1:CLEAR:RUN"DISC"
300 PRINT USING " in ###.# ms";(TIME-T!)/3:RETURN
