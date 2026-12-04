10 ' Coprocessor maths against BASIC's own
20 MODE 2:DEG:PRINT "COPROCESSOR MATHS AGAINST BASIC":PRINT
30 PRINT "angle","|CSIN","255*SIN","|CCOS","255*COS","|CATN of it"
40 FOR A=0 TO 255 STEP 32:S%=0:C%=0:T%=0:|CSIN,A,@S%:|CCOS,A,@C%:|CATN,S%,C%,@T%
50 D=A*360/256:PRINT A,S%,ROUND(255*SIN(D)),C%,ROUND(255*COS(D)),T%:NEXT
60 PRINT:PRINT "a","b","|CMUL (real)","a*b","|CDIV (real)","a/b"
70 RESTORE 300:FOR I=1 TO 6:READ A,B:R!=0:Q!=0:|CMUL,A,B,@R!:|CDIV,A,B,@Q!:PRINT A,B,R!,A*B,Q!,A/B:NEXT
80 PRINT:PRINT "Press a key":CALL &BB18:CLS
90 PRINT "n","|CSQR (real)","SQR(n)","|CSQR (integer)"
100 FOR N=0 TO 30000 STEP 3000:R!=0:R%=0:|CSQR,N,@R!:|CSQR,N,@R%:PRINT N,R!,SQR(N),R%:NEXT
110 PRINT:PRINT "Integer results round as BASIC rounds:"
120 FOR A=-9 TO 9 STEP 3:R%=0:|CDIV,A,2,@R%:B%=A/2:PRINT A;"/ 2 =";R%;" BASIC:";B%:NEXT
130 PRINT:PRINT "These print a message and leave the variable alone:"
140 PRINT "|CMUL,300,300,@R%  ";:R%=0:|CMUL,300,300,@R%
150 PRINT "|CDIV,1,0,@R!      ";:|CDIV,1,0,@R!
160 PRINT "|CSQR,-4,@R!       ";:|CSQR,-4,@R!
170 DIM Z%(2):PRINT "|CSIN,0,@Z%(1)     ";:|CSIN,0,@Z%(1)
180 PRINT:PRINT "Press a key for the menu":CALL &BB18:CLEAR:RUN"DISC"
300 DATA 3,4,300,300,-32767,32767,22,7,1,3,-500,7
