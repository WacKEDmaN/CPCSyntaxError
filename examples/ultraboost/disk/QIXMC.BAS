10 ' QIXMC in machine code (cpc/asm/qix.asm): loads QIXMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"QIXMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
