10 ' ULTRABOOST TEST DISC - menu. RUN"DISC"
20 CALL &BC02:MODE 2:DIM F$(42)
30 IF INP(&FF7F)<>&55 THEN PRINT "No Ultraboost card answers at &FF7F.":PRINT "Fit the card, then RUN";CHR$(34);"DISC";CHR$(34):END
35 |GFX:|GFX,0
40 PRINT TAB(30);"ULTRABOOST TEST DISC":PRINT TAB(17);"BASIC and machine code (MC) versions side by side"
50 RESTORE 200:N=0
60 READ A$,B$:IF A$="*" THEN 80
70 N=N+1:F$(N)=A$:LOCATE 1+((N-1)\21)*40,4+(N-1) MOD 21:PRINT USING "##";N;:PRINT "  ";LEFT$(B$,35):GOTO 60
80 LOCATE 1,25:INPUT "Number";K:IF K<1 OR K>N THEN 80
90 RUN F$(K)
200 DATA SELFTEST,"Self test: every command"
210 DATA INFO,"Card info: |UB |ROMS |COPRO"
220 DATA GFXTEST,"V9990 drawing commands"
230 DATA CANVAS,"CPC canvas, modes 0 1 2"
240 DATA MATHS,"Coprocessor maths vs BASIC"
250 DATA V9990,"V9990 hardware + commands"
260 DATA ROMDEMO,"Pseudo ROM: |HELLO"
270 DATA TEXT,"Fonts and text, both screens"
280 DATA MANDEL,"Mandelbrot explorer"
285 DATA RAYTRACE,"Raytraced scene, timed"
290 DATA CUBE,"3D cube, V9990 (BASIC)"
300 DATA CCUBE,"3D cube, CPC screen (BASIC)"
310 DATA CUBEMC,"3D shapes, either screen (MC)"
312 DATA DUAL,"3D on both screens at once (BASIC)"
314 DATA DUALMC,"3D on both screens at once (MC)"
316 DATA SOLID,"Solid 3D, both screens (BASIC)"
318 DATA SOLIDMC,"Solid 3D, both screens (MC)"
317 DATA TEXCUBE,"Textured 3D cube (BASIC)",VECTORS,"3D maths: a surface, |MPROJ"
319 DATA BOING,"Bouncing ball (BASIC)",BOINGMC,"Bouncing ball (MC)"
458 DATA DARKBASE,"Game: Dark Base, 3D shooter (MC)"
320 DATA QIX,"Lines on the CPC (BASIC)"
330 DATA QIXMC,"Lines on the CPC (MC)"
340 DATA DISCS,"Random shapes, V9990 (BASIC)"
350 DATA DISCSMC,"Random shapes, V9990 (MC)"
352 DATA TILES,"V9990 tiles + hw sprites (BASIC)"
354 DATA TILESMC,"V9990 tiles + hw sprites (MC)"
356 DATA SCROLL,"V9990 hardware scroll (BASIC)"
358 DATA CONSOLE,"V9990 as a text screen (|GCON)"
360 DATA SPRITES,"Moving objects, both (BASIC)"
370 DATA BLOBS,"16 balls, both screens (MC)"
380 DATA ASTRO,"Game: astro (BASIC)"
390 DATA ASTROMC,"Game: astro (MC)"
400 DATA SNAKE,"Game: snake (BASIC)"
410 DATA SNAKEMC,"Game: snake (MC)"
420 DATA DODGE,"Game: dodge (BASIC)"
430 DATA DODGEMC,"Game: dodge (MC)"
440 DATA BRICKS,"Game: bricks (BASIC)"
450 DATA BRICKSMC,"Game: bricks (MC)"
460 DATA *,*
