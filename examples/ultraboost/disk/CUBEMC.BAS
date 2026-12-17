10 ' CUBE in machine code (cpc/asm/cube.asm): loads CUBEMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="CUBEMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
