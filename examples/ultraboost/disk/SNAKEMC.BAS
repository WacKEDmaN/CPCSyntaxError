10 ' SNAKEMC in machine code (cpc/asm/snake.asm): loads SNAKEMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"SNAKEMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
