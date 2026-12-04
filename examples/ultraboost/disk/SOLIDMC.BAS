10 ' SOLID in machine code (cpc/asm/solid.asm): loads SOLIDMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"SOLIDMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
