10 ' DUAL in machine code (cpc/asm/dual.asm): loads DUALMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"DUALMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
