10 ' CUBE in machine code (cpc/asm/cube.asm): loads CUBEMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"CUBEMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
