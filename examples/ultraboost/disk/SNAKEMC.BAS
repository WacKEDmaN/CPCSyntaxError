10 ' SNAKEMC in machine code (cpc/asm/snake.asm): loads SNAKEMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="SNAKEMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
