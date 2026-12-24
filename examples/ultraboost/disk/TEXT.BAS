10 ' Fonts and text on both screens
20 MODE 1:PRINT "TEXT AND FONTS":PRINT
30 PRINT "Font 0 is built into the card (UB8)."
40 PRINT "|FONTGET,1 copies the CPC's own font"
50 PRINT "into card font 1; |FONTSAVE,1 would"
60 PRINT "keep it in the card's flash.":PRINT:PRINT "Press a key":|WAITKEY
70 |FONTGET,1
80 |GFX:|GCLS,0
90 |TSTYLE,0,1:Z$="Font 0 (UB8): The quick brown fox":|GTEXT,4,4,&FF,@Z$
100 |TSTYLE,1,1:Z$="Font 1 (the CPC's): jumps over it":|GTEXT,4,16,&FC,@Z$
110 |TSTYLE,0,2:Z$="SIZE 2":|GTEXT,4,32,&1C,@Z$
120 |TSTYLE,1,3:Z$="SIZE 3":|GTEXT,110,28,&E0,@Z$
130 |TSTYLE,0,4,&03:Z$=" BOX ":|GTEXT,4,60,&FF,@Z$
140 |TSTYLE,0,1:FOR I=0 TO 95:Z$=CHR$(32+I):|GTEXT,4+(I MOD 32)*8,104+(I\32)*10,32+I*2,@Z$:NEXT
150 |TSTYLE,1,2,&E3:Z$="Two lines"+CHR$(13)+"in one go":|GTEXT,4,140,&03,@Z$
160 GOSUB 900
170 MODE 1:|CANVAS,13:|CCLS
180 |TSTYLE,0,1:Z$="The CPC canvas: text in mode 1":|CTEXT,0,0,1,@Z$
190 |TSTYLE,1,1:Z$="Font 1 is the CPC's own font":|CTEXT,0,12,2,@Z$
200 |TSTYLE,0,2:Z$="SIZE 2":|CTEXT,0,30,3,@Z$
210 |TSTYLE,1,3,2:Z$="SIZE 3":|CTEXT,0,56,1,@Z$
220 |TSTYLE,0,1:FOR I=0 TO 95:Z$=CHR$(32+I):|CTEXT,(I MOD 40)*8,100+(I\40)*10,1+(I MOD 3),@Z$:NEXT
230 |CSHOW:|WAITKEY
240 |TSTYLE,0,1:|GFX,0:MODE 1:CLEAR:RUN"DISC"
900 |WAITKEY:RETURN
