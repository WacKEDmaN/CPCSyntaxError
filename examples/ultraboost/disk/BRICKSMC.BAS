10 ' BRICKSMC in machine code (cpc/asm/bricks.asm): loads BRICKSMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"BRICKSMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
