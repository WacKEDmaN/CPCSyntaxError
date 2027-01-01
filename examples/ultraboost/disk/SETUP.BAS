10 ' The card's settings: HDMI resolution, picture shape, what shows at the start, the logo, HDMI sound, the jingle. S keeps them in the card
20 DEFINT A-Z:DIM V(6),M(6),N$(6),T$(6,7),S(6),L(4),L$(4):|INKS:MODE 1
30 RESTORE 900:FOR I=0 TO 6:READ S(I),N$(I),M(I):FOR J=0 TO M(I):READ T$(I,J):NEXT:NEXT
40 X=0:FOR I=0 TO 6:|CFGGET,S(I),@X:V(I)=X:NEXT
50 |GFX:GOSUB 700:H=MIN(V(2),1):|SCREEN,H:C=0
60 PEN 1:PRINT "ULTRABOOST SETTINGS":PEN 3:PRINT STRING$(40,"-");:PEN 1
70 LOCATE 1,18:PRINT "Up, down    choose a setting":PRINT "Left, right change it":PRINT "S           keep them in the card":PRINT "T           HDMI: test picture / CPC":PRINT "V           volume levels":PRINT "Q           the menu"
100 GOSUB 600
110 K$=INKEY$:IF K$="" THEN 110 ELSE GOSUB 500
120 IF K=240 THEN C=(C+6) MOD 7:GOTO 100
130 IF K=241 THEN C=(C+1) MOD 7:GOTO 100
140 IF K=242 OR K=243 THEN D=(K-242)*2-1:IF C=0 THEN 300 ELSE V(C)=(V(C)+D+M(C)+1) MOD (M(C)+1):|CFG,S(C),V(C):IF S(C)=8 THEN |GFX:GOSUB 700:|SCREEN,H:GOTO 100 ELSE 100
150 IF K=83 THEN |CFGSAVE:GOTO 100
160 IF K=84 THEN H=1-H:|SCREEN,H:GOTO 100
165 IF K=86 THEN GOSUB 800:CLS:GOTO 60
170 IF K=81 THEN |GFX,0:CLEAR:RUN"DISC"
180 GOTO 110
300 ' another resolution: back to the old one after 10 seconds, in case the monitor can't show it
310 O=V(0)
320 V(0)=(V(0)+D+8) MOD 8:|CFG,0,V(0):GOSUB 600:LOCATE 1,23:PEN 2:PRINT "Can you see it on the HDMI monitor?":PRINT "ENTER: yes. Or it goes back in    s";:PEN 1:E!=TIME+3000
330 LOCATE 32,24:PRINT USING "##";MAX(0,(E!-TIME)/300);:K$=INKEY$:IF K$="" THEN IF TIME<E! THEN 330 ELSE 360
340 GOSUB 500:IF K=242 OR K=243 THEN D=(K-242)*2-1:GOTO 320
350 IF K=13 THEN 370
360 V(0)=O:|CFG,0,O
370 LOCATE 1,23:PRINT SPACE$(79);:GOTO 100
500 ' K = the key: the cursor keys 240-243 (up down left right), the joystick as them
510 K=ASC(UPPER$(K$)):IF K>7 AND K<12 THEN K=VAL(MID$("242243241240",(K-8)*3+1,3))
520 RETURN
600 ' the settings, the one chosen in reverse
610 FOR I=0 TO 6:LOCATE 1,3+I*2:PEN 1:PRINT N$(I);:LOCATE 15,3+I*2:IF I=C THEN PEN 0:PAPER 1
620 PRINT " ";T$(I,V(I));SPACE$(23-LEN(T$(I,V(I))));:PAPER 0:PEN 1:NEXT
630 X=0:|CFGGET,4,@X:LOCATE 1,16:IF X THEN PRINT "All kept in the card.        "; ELSE PEN 3:PRINT "Changed: press S to keep it. ";:PEN 1
640 RETURN
700 ' the V9990's test picture: the edges, and a circle that must look round (its dots are 9 wide to 8 high)
710 |GCLS,0:|GRECT,0,0,256,212,&FF:|GRECT,4,4,248,204,&1C:DEG:X=208:Y=106
715 FOR I=6 TO 360 STEP 6:J=128+80*COS(I):K=106+90*SIN(I):|GLINE,X,Y,J,K,&FC:X=J:Y=K:NEXT:RAD
720 |GLINE,128,10,128,202,&49:|GLINE,10,106,246,106,&49
730 FOR I=0 TO 7:|GBOX,64+I*16,122,16,16,I*36+INT(I/2):NEXT
740 A$="ULTRABOOST":|TSTYLE,0,1:|GTEXT,88,84,&FF,@A$:A$="ROUND ON YOUR TV?":|GTEXT,60,150,&FF,@A$:RETURN
800 ' how loud each kind of sound is on HDMI, in per cent (settings 9 to 13)
810 RESTORE 970:FOR I=0 TO 4:READ L$(I):X=0:|CFGGET,9+I,@X:L(I)=X:NEXT:G=0:CLS
820 PEN 1:PRINT "VOLUME ON HDMI":PEN 3:PRINT STRING$(40,"-");:PEN 1:LOCATE 1,18:PRINT "Up, down    choose a sound":PRINT "Left, right quieter, louder":PRINT "S           keep them in the card":PRINT "Q           back to the settings"
830 FOR I=0 TO 4:LOCATE 1,3+I*2:PEN 1:PRINT L$(I);:LOCATE 17,3+I*2:IF I=G THEN PEN 0:PAPER 1
840 PRINT USING " ###% ";L(I);:PAPER 0:PEN 2:PRINT " ";STRING$(L(I)/20,143);SPACE$(11-L(I)/20);:NEXT:PEN 1
850 X=0:|CFGGET,4,@X:LOCATE 1,16:IF X THEN PRINT "All kept in the card.        "; ELSE PEN 3:PRINT "Changed: press S to keep it. ";:PEN 1
860 K$=INKEY$:IF K$="" THEN 860 ELSE GOSUB 500
870 IF K=240 THEN G=(G+4) MOD 5 ELSE IF K=241 THEN G=(G+1) MOD 5
880 IF K=242 OR K=243 THEN L(G)=MAX(0,MIN(200,L(G)+(K-242)*10-5)):|CFG,9+G,L(G)
890 IF K=83 THEN |CFGSAVE
895 IF K=81 THEN RETURN ELSE 830
900 DATA 0,"Resolution",7,"720x576 at 50 Hz","640x480 at 60 Hz","800x600 at 60 Hz","1280x720 at 50 Hz","1280x720 50 Hz, slow","1280x720 at 60 Hz","720x576 at 60 Hz","1280x720 60 Hz, slow"
910 DATA 1,"Shape",2,"4:3, full height","16:9, full width","exact dots, sharpest"
920 DATA 2,"HDMI starts as",2,"the V9990","the CPC's screen","CPC, V9990 when used"
930 DATA 3,"Start-up logo",1,"off","on"

940 DATA 6,"HDMI sound",1,"off (plain DVI)","on: CPC PlayCity OPL4"
950 DATA 7,"Start jingle",1,"off","on"
960 DATA 8,"Colours",1,"256, the fastest","32768, smooth 3D"
970 DATA "CPC's AY","PlayCity","OPL4 FM","Wavetable","Samples, films"
