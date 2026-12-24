10 ' Demo: the maths engine. A wavy 3D surface of 49 points turned (MEULER), seen by a camera (MLOOK) through a perspective (MPERSP), joined into one matrix (MMUL); MPROJ takes all 49 points to the screen and GLIST draws the 84 lines, one call each
20 MODE 1:PRINT "3D MATHS (BASIC)":PRINT:PRINT "49 points of a surface: turned, seen":PRINT "by a camera, in perspective. One |MPROJ":PRINT "a frame projects them all."
30 PRINT:PRINT "Any key stops it."
40 DIM P(146),MV(15),MP(15),MC(15),MW(15),MT(15),EY(2),TG(2),UP(2),AN(2),X%(48),Y%(48),E%(335)
42 ' the 84 lines once: GLIST kind 12, a line from point i to point j of X%(), Y%()
44 Q=0:FOR J=0 TO 6:FOR I=0 TO 6:K=J*7+I:IF I<6 THEN E%(Q)=12:E%(Q+1)=K:E%(Q+2)=K+1:E%(Q+3)=&1F:Q=Q+4
46 IF J<6 THEN E%(Q)=12:E%(Q+1)=K:E%(Q+2)=K+7:E%(Q+3)=&FC:Q=Q+4
48 NEXT:NEXT
50 FOR J=0 TO 6:FOR I=0 TO 6:K=(J*7+I)*3:P(K)=(I-3)*20:P(K+2)=(J-3)*20:P(K+1)=10*SIN((I+J)*0.7):NEXT:NEXT
60 EY(1)=60:EY(2)=150:UP(1)=1:|MLOOK,@EY(0),@TG(0),@UP(0),@MV(0)
70 FV=60:AS=256/212:NR=10:FR=500:|MPERSP,@FV,@AS,@NR,@FR,@MP(0):|MMUL,@MP(0),@MV(0),@MC(0)
80 |GFX:|GCLS,0:|GBUF,2:|GCLS,0:N=0:T!=TIME
90 AN(1)=AN(1)+4:AN(0)=15*SIN(AN(1)/40):|MEULER,@AN(0),@MW(0):|MMUL,@MC(0),@MW(0),@MT(0)
100 ' each frame into the hidden page: cleared, the 84 lines in one call, then shown (GBUF,2: all drawing into the hidden page; GFLIP)
110 |MPROJ,@MT(0),@P(0),49,256,212,@X%(0),@Y%(0):|GCLS,0:|GLIST,@E%(0),84,0,0,@X%(0),@Y%(0):|GFLIP
160 N=N+1:IF N=10 THEN LOCATE 1,9:PRINT "FPS";INT(3000/(TIME-T!));" ":N=0:T!=TIME
170 IF INKEY$="" THEN 90
180 |GFX,0:CLEAR:RUN"DISC"
